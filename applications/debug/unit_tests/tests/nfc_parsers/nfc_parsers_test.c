/**
 * Tests for the NFC app's supported-card parsers (issue #1095): what some of them print for a known
 * card, plus a load check that covers all of them.
 *
 * The parsers live in .fal plugins of the NFC app, so the firmware cannot link them - but it does
 * not have to. They import only symbols the firmware already exports, so `firmware_api_interface`
 * alone resolves one; the NFC app's private table carries scene UI, which no parser touches, so no
 * CompositeApiResolver is needed here. Note that fbt only *warns* about an unresolved import in a
 * plugin - `do_strict_import_checks` is false for FlipperAppType.PLUGIN - so one ships silently,
 * which is what nfc_parsers_test_all_parsers_load exists to catch.
 *
 * A parser's parse() takes a loaded NfcDevice and writes a string: no radio, no card. verify() and
 * read() are the hardware half and stay out of scope.
 *
 * On fixtures: hand-building one is only safe where the format is documented outside of our parser,
 * like NDEF, or like every Bambu validation rule - a magic "GF" prefix, a filament-type string, an
 * ASCII test and a diameter range. A parser gated on a computed check digit, CRC or MAC must NOT
 * get a hand-built fixture: it would be built with the same algorithm the validator uses, so the
 * test would pass while the validator still rejected real cards. That is how #1091 stayed hidden
 * for four releases. Those parsers need dumps of real cards, which brings the privacy problem
 * #1095 describes. A card of a format that only our parser documents, like CSC with its XOR byte,
 * checks what is printed, not that the layout or the checksum is right.
 */
#include <furi.h>
#include <furi_hal_rtc.h>
#include <locale/locale.h>
#include <storage/storage.h>

#include <flipper_application/plugins/plugin_manager.h>
#include <nfc/helpers/nfc_data_generator.h>
#include <nfc/nfc_device.h>

#include <applications/main/nfc/plugins/supported_cards/nfc_supported_card_plugin.h>

#include "../test.h" // IWYU pragma: keep

// Must agree with NFC_SUPPORTED_CARDS_PLUGINS_PATH in the NFC app: APP_DATA_PATH() resolves
// against the calling thread's appid, so from here it would name the unit_tests directory
#define NFC_PARSERS_PLUGIN_DIR  EXT_PATH("apps_data/nfc/plugins")
#define NFC_PARSERS_FIXTURE_DIR EXT_PATH("unit_tests/nfc")

#define NFC_PARSERS_BAMBU_PLUGIN NFC_PARSERS_PLUGIN_DIR "/bambu_parser.fal"

#define NFC_PARSERS_NDEF_SLIX_PLUGIN NFC_PARSERS_PLUGIN_DIR "/ndef_slix_parser.fal"

#define NFC_PARSERS_BAMBU_FIXTURE      NFC_PARSERS_FIXTURE_DIR "/Bambu_PLA_Basic.nfc"
#define NFC_PARSERS_BAMBU_UNNORMALIZED NFC_PARSERS_FIXTURE_DIR "/Bambu_PLA_Basic_unnormalized.nfc"
#define NFC_PARSERS_BAMBU_WRONG_TYPE   NFC_PARSERS_FIXTURE_DIR "/Bambu_unknown_filament_type.nfc"

// What bambu_parse() renders from Bambu_PLA_Basic.nfc, in full, so a change to any one field fails
// here rather than drifting silently. The colour channels all differ, which pins the byte order.
#define NFC_PARSERS_BAMBU_EXPECTED \
    "\e#Bambu Lab Filament\n"      \
    "Type: PLA Basic\n"            \
    "Color: Black (#112233)\n"     \
    "Filament Code: 10101\n"       \
    "Prod: 2026-01-15 09:30\n"     \
    "\n\e#Configurations\n"        \
    "Hotend: 190-240 C\n"          \
    "Drying: 55 C for 8h\n"        \
    "Nozzle: >= 0.20mm\n"          \
    "\n\e#Specifications\n"        \
    "Weight: 1000g\n"              \
    "Diameter: 1.75mm\n"           \
    "Spool Width: 66.00mm\n"       \
    "Length: 330m\n"

#define NFC_PARSERS_EMV_PLUGIN  NFC_PARSERS_PLUGIN_DIR "/emv_parser.fal"
#define NFC_PARSERS_EMV_FIXTURE NFC_PARSERS_FIXTURE_DIR "/Emv_date_without_day.nfc"

#define NFC_PARSERS_SMARTRIDER_PLUGIN  NFC_PARSERS_PLUGIN_DIR "/smartrider_parser.fal"
#define NFC_PARSERS_SMARTRIDER_FIXTURE NFC_PARSERS_FIXTURE_DIR "/SmartRider_unnamed_concession.nfc"

#define NFC_PARSERS_SMARTRIDER_EXPECTED \
    "\e#SmartRider\n"                   \
    "Balance: $12.34\n"                 \
    "Concession: Unknown\n"             \
    "Serial: SR012345678\n"             \
    "Total Cost: $10.00\n"              \
    "Auto-Load: $5.00/$20.00\n"         \
    "\e#Tag On/Off History\n"           \
    "01/02/01 + 0950\n"                 \
    "01/02/01 - $3.25 0950\n"

typedef struct {
    Storage* storage;
    PluginManager* manager;
    NfcDevice* device;
    FuriString* parsed_data;
    LocaleDateFormat date_format;
    LocaleTimeFormat time_format;
    bool debug;
} NfcParsersTest;

static NfcParsersTest* test;

static void nfc_parsers_test_alloc(void) {
    test = malloc(sizeof(NfcParsersTest));
    test->storage = furi_record_open(RECORD_STORAGE);
    test->manager = NULL;
    test->device = nfc_device_alloc();
    // Owned by the suite, not by a test: mu_assert returns early, so a test cannot free its own
    test->parsed_data = furi_string_alloc();

    // Some parsers print dates and times as set by the user, and more fields in debug mode
    test->date_format = locale_get_date_format();
    test->time_format = locale_get_time_format();
    locale_set_date_format(LocaleDateFormatDMY);
    locale_set_time_format(LocaleTimeFormat24h);
    test->debug = furi_hal_rtc_is_flag_set(FuriHalRtcFlagDebug);
    if(test->debug) furi_hal_rtc_reset_flag(FuriHalRtcFlagDebug);
}

static void nfc_parsers_test_free(void) {
    furi_check(test);
    locale_set_date_format(test->date_format);
    locale_set_time_format(test->time_format);
    if(test->debug) furi_hal_rtc_set_flag(FuriHalRtcFlagDebug);
    if(test->manager) plugin_manager_free(test->manager);
    furi_string_free(test->parsed_data);
    nfc_device_free(test->device);
    furi_record_close(RECORD_STORAGE);
    free(test);
    test = NULL;
}

/**
 * Load one parser plugin by path, or NULL. Asserts nothing, so a caller's own assertion reports
 * the failure instead of overwriting it.
 *
 * The returned pointer lives in the loaded plugin's mapped pages, so it dangles after the next
 * call and after nfc_parsers_test_free(). Only one plugin is held at a time: the 45 parsers do not
 * all fit in RAM together.
 */
static const NfcSupportedCardsPlugin* nfc_parsers_test_load(const char* path) {
    if(test->manager) plugin_manager_free(test->manager);
    test->manager = plugin_manager_alloc(
        NFC_SUPPORTED_CARD_PLUGIN_APP_ID,
        NFC_SUPPORTED_CARD_PLUGIN_API_VERSION,
        // NULL means firmware_api_interface, which is the whole point: no app-private symbols
        NULL);

    // Checks the appid and the API version too. An unresolved import surfaces here, as a loader
    // error.
    PluginManagerError error = plugin_manager_load_single(test->manager, path);
    if(error != PluginManagerErrorNone) {
        // printf: FURI_LOG goes to the log channel, not to this command's output
        printf("%s: load failed, error %d\r\n", path, error);
        return NULL;
    }

    return plugin_manager_get_ep(test->manager, 0);
}

MU_TEST(nfc_parsers_test_bambu_pla_basic) {
    mu_assert(
        nfc_device_load(test->device, NFC_PARSERS_BAMBU_FIXTURE),
        "could not load " NFC_PARSERS_BAMBU_FIXTURE "\r\n");

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_BAMBU_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_BAMBU_PLUGIN "\r\n");
    mu_assert_int_eq(plugin->protocol, nfc_device_get_protocol(test->device));

    furi_string_reset(test->parsed_data);
    mu_assert(
        plugin->parse(test->device, test->parsed_data), "bambu parse() declined its own card\r\n");
    mu_assert_string_eq(NFC_PARSERS_BAMBU_EXPECTED, furi_string_get_cstr(test->parsed_data));
}

/**
 * A real tag spells the variant id with a trailing zero the lookup table does not carry, so
 * bambu_normalize_variant_id() has to strip it. Getting this wrong renders "Unknown filament" for
 * genuine spools - quiet, cosmetic-looking, and the same shape as #1091.
 */
MU_TEST(nfc_parsers_test_bambu_unnormalized_variant) {
    mu_assert(
        nfc_device_load(test->device, NFC_PARSERS_BAMBU_UNNORMALIZED),
        "could not load " NFC_PARSERS_BAMBU_UNNORMALIZED "\r\n");

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_BAMBU_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_BAMBU_PLUGIN "\r\n");

    furi_string_reset(test->parsed_data);
    mu_assert(
        plugin->parse(test->device, test->parsed_data),
        "bambu parse() declined a card whose variant id only needed normalizing\r\n");
    // Identical to the canonical card: the trailing zero must make no difference
    mu_assert_string_eq(NFC_PARSERS_BAMBU_EXPECTED, furi_string_get_cstr(test->parsed_data));
}

/**
 * Every parser of a protocol runs against every card of that protocol, and the first one to claim
 * a card wins, so a false positive hides the right parser's output.
 *
 * This card clears the "GF" prefix, the printable-ASCII check and the diameter range, and fails
 * only on the filament type. A card that failed the first check instead would leave this test
 * passing with every later rule deleted.
 */
MU_TEST(nfc_parsers_test_bambu_declines_near_miss) {
    mu_assert(
        nfc_device_load(test->device, NFC_PARSERS_BAMBU_WRONG_TYPE),
        "could not load " NFC_PARSERS_BAMBU_WRONG_TYPE "\r\n");

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_BAMBU_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_BAMBU_PLUGIN "\r\n");

    furi_string_reset(test->parsed_data);
    mu_assert(
        !plugin->parse(test->device, test->parsed_data),
        "bambu parse() claimed a card whose filament type it does not know\r\n");
}

/** A factory-blank card of the right protocol carries nothing any parser should claim. */
MU_TEST(nfc_parsers_test_bambu_declines_blank_card) {
    nfc_data_generator_fill_data(NfcDataGeneratorTypeMfClassic1k_4b, test->device);

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_BAMBU_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_BAMBU_PLUGIN "\r\n");

    furi_string_reset(test->parsed_data);
    mu_assert(
        !plugin->parse(test->device, test->parsed_data),
        "bambu parse() claimed a factory-blank card\r\n");
}

/**
 * The DESFire poller skips a file it needs a key to read, keeps the read successful, and saves the
 * card without that file's data, so its settings can promise bytes the card never gave. A parser
 * that trusted the settings reached simple_array_cget_data() on an empty array, and its
 * furi_check took the whole Flipper down on reading or opening such a card.
 */
MU_TEST(nfc_parsers_test_desfire_declines_unread_file) {
    static const struct {
        const char* plugin;
        const char* fixture;
    } cases[] = {
        {NFC_PARSERS_PLUGIN_DIR "/opal_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Opal_unread_file.nfc"},
        {NFC_PARSERS_PLUGIN_DIR "/myki_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Myki_unread_file.nfc"},
        {NFC_PARSERS_PLUGIN_DIR "/itso_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Itso_unread_file.nfc"},
    };

    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        mu_assert(nfc_device_load(test->device, cases[i].fixture), cases[i].fixture);

        const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(cases[i].plugin);
        mu_assert(plugin && plugin->parse, cases[i].plugin);

        furi_string_reset(test->parsed_data);
        mu_assert(!plugin->parse(test->device, test->parsed_data), cases[i].plugin);
    }
}

/**
 * The concession table has NULL gaps for the codes nobody has named. This card carries one of them
 * (3), and the NULL reached a %s, which faults on the Flipper.
 */
MU_TEST(nfc_parsers_test_smartrider_unnamed_concession) {
    mu_assert(
        nfc_device_load(test->device, NFC_PARSERS_SMARTRIDER_FIXTURE),
        "could not load " NFC_PARSERS_SMARTRIDER_FIXTURE "\r\n");

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_SMARTRIDER_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_SMARTRIDER_PLUGIN "\r\n");

    furi_string_reset(test->parsed_data);
    mu_assert(
        plugin->parse(test->device, test->parsed_data),
        "smartrider parse() declined its own card\r\n");
    mu_assert_string_eq(NFC_PARSERS_SMARTRIDER_EXPECTED, furi_string_get_cstr(test->parsed_data));
}

/**
 * Two SLIX cards with no NDEF to read. One gave no blocks at all, which the poller accepts because
 * Get System Info is optional. The other declares a zero-length data area, which used to wrap into
 * an unbounded one and let the message length on the card run through the heap. Both crashed.
 */
MU_TEST(nfc_parsers_test_slix_ndef_declines_missing_data) {
    static const char* const fixtures[] = {
        NFC_PARSERS_FIXTURE_DIR "/Slix_no_memory.nfc",
        NFC_PARSERS_FIXTURE_DIR "/Slix_ndef_zero_area.nfc",
    };

    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_NDEF_SLIX_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_NDEF_SLIX_PLUGIN "\r\n");

    for(size_t i = 0; i < COUNT_OF(fixtures); i++) {
        mu_assert(nfc_device_load(test->device, fixtures[i]), fixtures[i]);
        mu_assert_int_eq(plugin->protocol, nfc_device_get_protocol(test->device));

        furi_string_reset(test->parsed_data);
        mu_assert(!plugin->parse(test->device, test->parsed_data), fixtures[i]);
    }
}

#define NFC_PARSERS_DECLINED "(declined)"

/** What a parser prints for a card, in full, or that it declines the card. */
MU_TEST(nfc_parsers_test_expected_text) {
    static const struct {
        const char* plugin;
        const char* fixture;
        const char* expected;
    } cases[] = {
        // Every record type that the parser knows. The first text and the URL end with a \0, which
        // must not hide the rest. In the second text the language code is longer than 2 letters,
        // the second Bluetooth record has a name after the MAC, and the second contact has more
        // than 256 bytes without a line end, which was an endless loop.
        {NFC_PARSERS_PLUGIN_DIR "/ndef_ul_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Ntag216_ndef_records.nfc",
         "\e#NDEF Format Data\n"
         "Card: NTAG216\n"
         "\e*> M1-R1: Text\n"
         "Hello\n\n"
         "\e*> M1-R2: Text\n"
         "Hi\n\n"
         "\e*> M1-R3: URL\n"
         "https://www.example.com/a b\n\n"
         "\e*> M1-R4: Phone\n"
         "+123\n\n"
         "\e*> M1-R5: Mail\n"
         "a@example.com\n\n"
         "\e*> M1-R6: SmartPoster\n"
         "Contained records below\n\n"
         "\e*> SP-R1: URL\n"
         "https://example.org\n\n"
         "\e*> SP-R2: Text\n"
         "Title\n\n"
         "\e*> M1-R7: BT MAC\n"
         "00:0C:78:51:C4:06\n\n"
         "\e*> M1-R8: BT MAC\n"
         "00:0C:78:51:C4:06\n\n"
         "\e*> M1-R9: Contact\n"
         "N:Doe;Jo\r\n\n"
         "\e*> M1-R10: Contact\n\n"
         "\e*> M1-R11: WiFi\n"
         "SSID: Home\n"
         "AUTH: WPA2 Personal\n"
         "PWD: password\n"},
        // The length of its record wrapped the position back to the start of the same record, which
        // was printed until the Flipper ran out of memory
        {NFC_PARSERS_PLUGIN_DIR "/ndef_ul_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Ntag213_ndef_length_wrap.nfc",
         NFC_PARSERS_DECLINED},
        // The second directory of a 4K card is for sectors 17 to 39
        {NFC_PARSERS_PLUGIN_DIR "/ndef_mfc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Mfc4k_ndef_mad2.nfc",
         "\e#NDEF Format Data\n"
         "Card: Mifare Classic 4K\n"
         "\e*> M1-R1: Text\n"
         "Sector 17, goes on after the trailer in 18\n"
         "\e*> M2-R1: Text\n"
         "Sector 32\n"},
        // Digit 13 of the card number, the first one from the second 8 bytes, is a zero
        {NFC_PARSERS_PLUGIN_DIR "/itso_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Itso_leading_zero.nfc",
         "\e#ITSO Card\n"
         "633597 0123 0001 2345 \n"
         "Expiry: 05-11-2026"},
        // -$0.50 has no dollars to carry the sign
        {NFC_PARSERS_PLUGIN_DIR "/clipper_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Clipper_negative_cents.nfc",
         "\e#Clipper\n"
         "Serial: 1234567890\n"
         "Balance: -$0.50\n"
         "Type: Card\n"
         "\e#Last Update\n"
         "Date: 15-01-2026\n"
         "Time: 09:30:00 (UTC)\n"
         "Terminal: 0x1234\n"
         "Transaction Id: 42\n"
         "Counter: 7\n"
         "\e#Ride Record\n"
         "Date: 15-01-2026\n"
         "Time: 09:30:00 (UTC)\n"
         "Fare: -$1.75\n"
         "Agency: Muni (0012)\n"
         "On: Embarcadero (0005)\n"
         "Vehicle id: 1234\n"
         "\e#Ride Record\n"
         "Date: 15-01-2026\n"
         "Time: 09:30:00 (UTC)\n"
         "Fare: $2.50\n"
         "Agency: Muni (0012)\n"
         "On: Embarcadero (0005)\n"
         "Vehicle id: 2345\n"},
        // Layouts E3, E2 and F0B. The first two are as in TroikaPurseE3.kt and TroikaLayoutE2.kt of
        // Metrodroid. The ride of E3 started with the MCC and went on with the monorail
        {NFC_PARSERS_PLUGIN_DIR "/troika_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Troika_three_tickets.nfc",
         "\e#Troyka card\n"
         "::::::::::::::::::::::[ Metro ]:::::::::::::::::::::Number: 1234567890\n"
         "Use before: 31.12.2030\n"
         "Balance: 1234 rub\n"
         "Trip from: 15.01.2026 09:30\n"
         "Transport: Monorail\n"
         "Validator: 12345\n"
         "Fare: 90 minutes\n"
         "::::::::::::::::::::::[ Ediny ]::::::::::::::::::::::Number: 1234567891\n"
         "Use before: 31.12.2030\n"
         "Trips left: 20\n"
         "Valid from: 15.01.2026\n"
         "Valid to: 13.02.2026\n"
         "Trip from: 20.01.2026 08:15\n"
         "Validator: 12345\n"
         "::::::::::::::::::::::::[ TAT ]:::::::::::::::::::::::Number: 1234567892\n"
         "Valid from: 15.01.2026\n"
         "Valid to: 15.02.2026\n"},
        // Layout A, which has no "use before" date, and a purse without a ride
        {NFC_PARSERS_PLUGIN_DIR "/troika_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Troika_layout_A.nfc",
         "\e#Troyka card\n"
         "::::::::::::::::::::::[ Metro ]:::::::::::::::::::::Number: 1234567890\n"
         "Trips left: 1\n"
         "Valid from: 15.01.2017\n"
         "Valid to: 19.01.2017\n"
         "Trip from: 15.01.2017 09:30\n"
         "Trip switch: 15.01.2017 10:10\n"
         "Transport: Monorail\n"
         "Validator: 12345\n"
         "::::::::::::::::::::::[ Ediny ]::::::::::::::::::::::Number: 1234567891\n"
         "Use before: 31.12.2030\n"
         "Balance: 500 rub\n"},
        // A hybrid card, which the parsers of its two halves leave to this one
        {NFC_PARSERS_PLUGIN_DIR "/two_cities_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Two_cities.nfc",
         "\e#Troika\n"
         "Number: 1234567890\n"
         "Use before: 31.12.2030\n"
         "Balance: 1234 rub\n"
         "Trip from: 15.01.2026 09:30\n"
         "Transport: Monorail\n"
         "Validator: 12345\n"
         "Fare: 90 minutes\n"
         "\e#Plantain\n"
         "Number: 9643 3078 0178 2601 2642 7162 09\n"
         "Balance: 123 RUB"},
        {NFC_PARSERS_PLUGIN_DIR "/two_cities_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Two_cities_no_ticket.nfc",
         "\e#Troika\n"
         "Number: 1234567890\n"
         "Use before: 31.12.2030\n"
         "\e#No ticket\n"
         "\e#Plantain\n"
         "Number: 9643 3078 0178 2601 2642 7162 09\n"
         "Balance: Unknown"},
        {NFC_PARSERS_PLUGIN_DIR "/troika_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Two_cities.nfc",
         NFC_PARSERS_DECLINED},
        {NFC_PARSERS_PLUGIN_DIR "/plantain_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Two_cities.nfc",
         NFC_PARSERS_DECLINED},
        {NFC_PARSERS_PLUGIN_DIR "/two_cities_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Plantain_ppk_ticket.nfc",
         NFC_PARSERS_DECLINED},
        // The name of the tariff has a percent sign
        {NFC_PARSERS_PLUGIN_DIR "/zolotaya_korona_online_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Zolotaya_korona_online_student.nfc",
         "\e#Zolotaya korona\n"
         "Card number: 9643012345678901234\n"
         "Tariff: 04.01: Student (50% discount)\n"
         "Region: 54\n"},
        // The example from github.com/megabug/gallagher-research
        {NFC_PARSERS_PLUGIN_DIR "/gallagher_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Gallagher.nfc",
         "\e#Gallagher NZ\n"
         "Facility A9876\n"
         "Card 1234 (IL 1)"},
        // The UID has 4 bytes, not 7
        {NFC_PARSERS_PLUGIN_DIR "/hi_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Hi_card.nfc",
         "\e#HI! Card\n"
         "UID: 11 22 33 44\n"},
        // The number of rides is not known for this layout
        {NFC_PARSERS_PLUGIN_DIR "/all_in_one_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/All_in_one_unknown_layout.nfc",
         "\e#All-In-One\n"
         "Number: 1234567890"},
        {NFC_PARSERS_PLUGIN_DIR "/all_in_one_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/All_in_one_no_rides_left.nfc",
         "\e#All-In-One\n"
         "Number: 1234567890\n"
         "Rides left: 0"},
        // Has the header of a Ventra ticket, but the month is 15
        {NFC_PARSERS_PLUGIN_DIR "/ventra_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Ventra_invalid_month.nfc",
         NFC_PARSERS_DECLINED},
        // The status and the second ticket each start on a new line
        {NFC_PARSERS_PLUGIN_DIR "/szppk_so_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Szppk_two_tickets.nfc",
         "\e#SZPPK Transport Card\n"
         "Type:> 5 days unlim.\n"
         "From:>1E1111\n"
         "To:>1E2222\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Status:> UNKNOWN (55)\n"
         "PPK CNT: 005\n"
         "\e#Second Ticket:\n"
         "Type:> 10 rides\n"
         "From:>1E3333\n"
         "To:>1E4444\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Rides remain: 09\n"
         "Status:> ENTERED STATION\n"
         "Sta name:> 1E3333\n"
         "Last pass on:> 16-01-2026\n"
         "Pass time:> 18:05\n"
         "PPK CNT: 006\n"},
        {NFC_PARSERS_PLUGIN_DIR "/sk_tk_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Skppk_two_tickets.nfc",
         "\e#SKPPK Transport Card\n"
         "Type: Unknown, 0x07\n"
         "From:>1f1111\n"
         "To:>1F2222\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Status:> UNKNOWN (55)\n"
         "PPK CNT: 005\n"
         "\e#Second Ticket:\n"
         "Type:> 10 rides\n"
         "From:>1f3333\n"
         "To:>1F4444\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Rides remain: 09\n"
         "Status:> ENTERED STATION\n"
         "Sta name:> 1F3333\n"
         "Last pass on:> 16-01-2026\n"
         "Pass time:> 18:05\n"
         "PPK CNT: 006\n"},
        {NFC_PARSERS_PLUGIN_DIR "/sev_tk_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Sevppk_two_tickets.nfc",
         "\e#SevPPK Transport Card\n"
         "Type:> 5 days unlim.\n"
         "From:>1f1111\n"
         "To:>1F2222\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Status:> UNKNOWN (55)\n"
         "PPK CNT: 005\n"
         "\e#Second Ticket:\n"
         "Type:> 10 rides\n"
         "From:>1f3333\n"
         "To:>1F4444\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Rides remain: 09\n"
         "Status:> EXITED STATION\n"
         "Sta name:> 1F4444\n"
         "Last pass on:> 16-01-2026\n"
         "Pass time:> 18:05\n"
         "PPK CNT: 006\n"},
        // The first ticket is from the 15th to the 15th of the next month, the second one for one day.
        // The card number is as in PodorozhnikTransitData.kt of Metrodroid
        {NFC_PARSERS_PLUGIN_DIR "/plantain_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Plantain_ppk_ticket.nfc",
         "\e#Plantain Card\n"
         "Number: 9643 3078 0178 2601 2642 7162 09\n"
         "Balance: 123 RUB\n"
         "Metro Trips: 3\n"
         "Ground Trips: 4\n"
         "Last Trip: 15.01.2026 09:30\n"
         "Validator: 1234\n"
         "Fare: 70 RUB\n"
         "Refilled on: 10.01.2026 12:00\n"
         "Amount: 500 RUB\n"
         "PPK keys installed:> YES\n"
         "\n"
         "\e#PPK Ticket:\n"
         "Type:> 2 rides (Sat.-Mon.)\n"
         "From:> 1E1111\n"
         "To:> 1E2222\n"
         "Valid From: 15-01-2026\n"
         "Valid thru:  15-02-2026\n"
         "Direction: Round-trip <<-->>\n"
         "Rides left:> 01\n"
         "Status:> EXITED STATION\n"
         "Sta name:> 1E2222\n"
         "Last pass on:> 15-01-2026\n"
         "Pass time:> 09:30\n"
         "SYS N:> 123456\n"
         "PPK CNT:> 007\n"
         "\n"
         "Second PPK Ticket:\n"
         "Type:> 1 ride\n"
         "From:> 1E3333\n"
         "To:> 1E4444\n"
         "Valid On: 15-01-2026\n"
         "Direction: One-way ->>\n"
         "Rides left:> 01\n"
         "Status:> TICKET IS READY\n"
         "SYS N:> 0\n"
         "PPK CNT:> 000"},
        // The high bits of the region are next to the card number, and FFFF is no date, as in
        // UmarshTransitData.kt of Metrodroid
        {NFC_PARSERS_PLUGIN_DIR "/umarsh_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Umarsh_region_52.nfc",
         "\e#Umarsh\n"
         "Card number: 123456789\n"
         "Region: 52\n"
         "Terminal number: 1234567\n"
         "Refill counter: 5\n"
         "Balance: 250.75 RUR\n"
         "Expires: 31.12.2030\n"
         "Last refill: 15.01.2026"},
        // Common value blocks in the ticket sector
        {NFC_PARSERS_PLUGIN_DIR "/umarsh_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Umarsh_lookalike.nfc",
         NFC_PARSERS_DECLINED},
        {NFC_PARSERS_PLUGIN_DIR "/csc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Csc_card.nfc",
         "\e#CSC Service Works\n"
         "UID: 1144201745\n"
         "Balance: 3.50 USD\n"
         "Last Top-up: 20.00 USD\n"
         "Top-up Count: 3\n"
         "Card Usages Left: 4567"},
        // The same value in both balance blocks, and an empty refill block, whose checksum is valid
        {NFC_PARSERS_PLUGIN_DIR "/csc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Csc_lookalike_no_topup.nfc",
         NFC_PARSERS_DECLINED},
        // All data bytes are FF, whose checksum is valid too
        {NFC_PARSERS_PLUGIN_DIR "/csc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Csc_lookalike_ff.nfc",
         NFC_PARSERS_DECLINED},
        {NFC_PARSERS_PLUGIN_DIR "/zolotaya_korona_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Zolotaya_korona.nfc",
         "\e#Zolotaya korona\n"
         "Card number: 9643012345678901234\n"
         "Region: 76\n"
         "Balance: 111.95 RUR\n"
         "Prev. balance: 123.45 RUR\n"
         "Last refill amount: 500.00 RUR\n"
         "Refill counter: 8\n"
         "Last refill: 10.01.2026 at 12:00\n"
         "Refill machine id: 4321\n"
         "Last trip: 15.01.2026 at 09:30\n"
         "Track number: 6\n"
         "Validator: J012345"},
        // A card that was never used, and the key of its purse is not known
        {NFC_PARSERS_PLUGIN_DIR "/zolotaya_korona_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Zolotaya_korona_no_purse_key.nfc",
         "\e#Zolotaya korona\n"
         "Card number: 9643012345678901234\n"
         "Region: 76\n"
         "Balance: Unknown\n"
         "Last refill: None\n"
         "Last trip: None"},
        // Sectors 4 (trips) and 6 (purse) were not read
        {NFC_PARSERS_PLUGIN_DIR "/zolotaya_korona_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Zolotaya_korona_only_info.nfc",
         "\e#Zolotaya korona\n"
         "Card number: 9643012345678901234\n"
         "Region: 76\n"
         "Balance: Unknown\n"
         "Last refill: Unknown\n"
         "Last trip: Unknown"},
        // 8 of the 10 places for a transaction are empty
        {NFC_PARSERS_PLUGIN_DIR "/charliecard_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Charliecard_two_trips.nfc",
         "\e#CharlieCard\n"
         "Serial: 5-287454020\n"
         "Bal: $12.50\n"
         "Type: Adult\n"
         "Trip Count: 7\n"
         "Issued: 10.01.2026  12:00\n"
         "Expiry: None\n"
         "Transactions:\n"
         "15.01.2026  09:30\n"
         "-$1.70   #1234\n"
         "\n"
         "10.01.2026  12:00\n"
         "+$20.00   #100\n"},
        // The use counter is one more than the trips, but here it is 0
        {NFC_PARSERS_PLUGIN_DIR "/charliecard_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Charliecard_counter_zero.nfc",
         "\e#CharlieCard\n"
         "Serial: 5-287454020\n"
         "Bal: $12.50\n"
         "Type: Adult\n"
         "Trip Count: 0\n"
         "Issued: 10.01.2026  12:00\n"
         "Expiry: None\n"
         "Transactions: None"},
        // The NDEF parser claims this card too, so in the app it must run later
        {NFC_PARSERS_PLUGIN_DIR "/sonicare_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Sonicare_head.nfc",
         "\e#Philips Sonicare head\n"
         "Color: White\n"
         "Time brushed: 01:16:07\n"},
    };

    size_t failed = 0;
    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(cases[i].plugin);

        if(!plugin || !plugin->parse) {
            furi_string_set(test->parsed_data, "(no parser)");
        } else if(!nfc_device_load(test->device, cases[i].fixture)) {
            furi_string_set(test->parsed_data, "(no card)");
        } else if(plugin->protocol != nfc_device_get_protocol(test->device)) {
            furi_string_set(test->parsed_data, "(card of another protocol)");
        } else {
            furi_string_reset(test->parsed_data);
            if(!plugin->parse(test->device, test->parsed_data)) {
                furi_string_set(test->parsed_data, NFC_PARSERS_DECLINED);
            }
        }
        if(furi_string_equal(test->parsed_data, cases[i].expected)) continue;

        // Printed here, not asserted: keep going so one bad card does not hide the rest
        printf(
            "%s\r\nexpected:\r\n%s\r\ngot:\r\n%s\r\n",
            cases[i].fixture,
            cases[i].expected,
            furi_string_get_cstr(test->parsed_data));
        failed++;
    }

    mu_assert_int_eq(0, failed);
}

/** An expiration date from the track data has no day. It must be right in every date format. */
MU_TEST(nfc_parsers_test_emv_date_without_day) {
    static const struct {
        LocaleDateFormat date_format;
        const char* expected;
    } cases[] = {
        {LocaleDateFormatDMY, "Effective: 15.01.2026\nExpires: 12.2030\n"},
        {LocaleDateFormatMDY, "Effective: 01/15/2026\nExpires: 12/2030\n"},
        {LocaleDateFormatYMD, "Effective: 2026/01/15\nExpires: 12/2030\n"},
    };

    mu_assert(
        nfc_device_load(test->device, NFC_PARSERS_EMV_FIXTURE),
        "could not load " NFC_PARSERS_EMV_FIXTURE "\r\n");
    const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(NFC_PARSERS_EMV_PLUGIN);
    mu_assert(plugin && plugin->parse, "could not load " NFC_PARSERS_EMV_PLUGIN "\r\n");

    size_t failed = 0;
    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        locale_set_date_format(cases[i].date_format);
        furi_string_reset(test->parsed_data);
        if(plugin->parse(test->device, test->parsed_data) &&
           furi_string_search_str(test->parsed_data, cases[i].expected) != FURI_STRING_FAILURE)
            continue;

        printf("%s\r\ngot:\r\n%s\r\n", cases[i].expected, furi_string_get_cstr(test->parsed_data));
        failed++;
    }
    locale_set_date_format(LocaleDateFormatDMY);

    mu_assert_int_eq(0, failed);
}

/** Tags with a text that is longer than the limit. It has to end early, and say so. */
MU_TEST(nfc_parsers_test_ndef_limits_text) {
    static const struct {
        const char* plugin;
        const char* fixture;
    } cases[] = {
        // Binary data, then a long URL
        {NFC_PARSERS_PLUGIN_DIR "/ndef_t4t_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Type4_ndef_long.nfc"},
        {NFC_PARSERS_PLUGIN_DIR "/ndef_mfc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Mfc1k_ndef_empty_messages.nfc"},
        // Sector 1 reaches the limit too, but it is not valid, so its text is dropped with the mark
        {NFC_PARSERS_PLUGIN_DIR "/ndef_mfc_parser.fal",
         NFC_PARSERS_FIXTURE_DIR "/Mfc4k_ndef_cut_after_invalid.nfc"},
    };

    for(size_t i = 0; i < COUNT_OF(cases); i++) {
        mu_assert(nfc_device_load(test->device, cases[i].fixture), cases[i].fixture);

        const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(cases[i].plugin);
        mu_assert(plugin && plugin->parse, cases[i].plugin);

        furi_string_reset(test->parsed_data);
        mu_assert(plugin->parse(test->device, test->parsed_data), cases[i].fixture);
        mu_assert(furi_string_size(test->parsed_data) < 10 * 1024, cases[i].fixture);
        mu_assert(
            furi_string_end_with(test->parsed_data, "[Too long, cut here]\n"), cases[i].fixture);
    }
}

/**
 * Every parser must load and expose a usable interface. This is the check the build does not do:
 * an unresolved import in a plugin is only a warning at build time, and in the app a parser that
 * fails to load is skipped in silence, so a parser can stop working without anything saying so. One
 * plugin is held at a time, since all 45 together do not fit.
 */
MU_TEST(nfc_parsers_test_all_parsers_load) {
    File* dir = storage_file_alloc(test->storage);
    mu_assert(
        storage_dir_open(dir, NFC_PARSERS_PLUGIN_DIR),
        "could not open " NFC_PARSERS_PLUGIN_DIR "\r\n");

    FuriString* path = furi_string_alloc();
    char name[256];
    size_t loaded = 0;
    size_t failed = 0;

    while(storage_dir_read(dir, NULL, name, sizeof(name))) {
        if(!strstr(name, NFC_SUPPORTED_CARDS_PLUGIN_SUFFIX)) continue;

        furi_string_printf(path, "%s/%s", NFC_PARSERS_PLUGIN_DIR, name);
        const NfcSupportedCardsPlugin* plugin = nfc_parsers_test_load(furi_string_get_cstr(path));

        // Without the flag, this one hides what the Sonicare parser prints
        const bool is_generic = strcmp(name, "ndef_ul" NFC_SUPPORTED_CARDS_PLUGIN_SUFFIX) == 0;
        if(plugin && plugin->parse && plugin->protocol < NfcProtocolNum &&
           plugin->is_generic == is_generic) {
            loaded++;
        } else {
            // Named here, not just counted: keep going so one bad plugin does not hide the rest
            printf("%s does not load, or its is_generic is wrong\r\n", name);
            failed++;
        }
    }

    furi_string_free(path);
    storage_dir_close(dir);
    storage_file_free(dir);

    mu_assert_int_eq(0, failed);
    mu_assert(loaded > 0, "found no parser plugins at all - are the resources deployed?\r\n");
}

MU_TEST_SUITE(nfc_parsers) {
    nfc_parsers_test_alloc();

    MU_RUN_TEST(nfc_parsers_test_bambu_pla_basic);
    MU_RUN_TEST(nfc_parsers_test_bambu_unnormalized_variant);
    MU_RUN_TEST(nfc_parsers_test_bambu_declines_near_miss);
    MU_RUN_TEST(nfc_parsers_test_bambu_declines_blank_card);
    MU_RUN_TEST(nfc_parsers_test_desfire_declines_unread_file);
    MU_RUN_TEST(nfc_parsers_test_smartrider_unnamed_concession);
    MU_RUN_TEST(nfc_parsers_test_slix_ndef_declines_missing_data);
    MU_RUN_TEST(nfc_parsers_test_expected_text);
    MU_RUN_TEST(nfc_parsers_test_emv_date_without_day);
    MU_RUN_TEST(nfc_parsers_test_ndef_limits_text);
    MU_RUN_TEST(nfc_parsers_test_all_parsers_load);

    nfc_parsers_test_free();
}

int run_minunit_test_nfc_parsers(void) {
    MU_RUN_SUITE(nfc_parsers);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_nfc_parsers)
