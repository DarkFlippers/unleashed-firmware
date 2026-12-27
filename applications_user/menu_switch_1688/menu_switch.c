#include "package_check.h"
#include "pinned_packages.inc"

#include <furi.h>
#include <furi_hal.h>
#include <dialogs/dialogs.h>
#include <gui/gui.h>
#include <gui/modules/submenu.h>
#include <gui/view_dispatcher.h>
#include <loader/loader.h>
#include <power/power_service/power.h>
#include <storage/storage.h>
#include <toolbox/version.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define STOCK        0u
#define MENU2        1u
#define NO_CHOICE    2u
#define MIN_BATTERY  50u
#define MIN_INT_FREE (8u * 1024u) // Stock update_operation_prepare requirement
#define MIN_SD_FREE  (16u * 1024u * 1024u) // Conservative buffer for backup and resource reinstall

// STM32WB55 FLASH->SFR: offset 0x80. SFSA is its low byte.
// Same *read-only* bound used by furi_hal_flash_get_free_end_address (not a FAP export).
#define STM32WB55_FLASH_SFR (*(const volatile uint32_t*)UINT32_C(0x58004080))
#define MIN_SFSA            215u

typedef struct {
    ViewDispatcher* dispatcher;
    uint32_t selected;
} SwitchChooser;

typedef struct {
    File* file;
    ViewPort* port;
    uint32_t total;
    uint32_t processed;
    atomic_uint displayed;
} SwitchCheck;

static void choose(void* context, uint32_t index) {
    SwitchChooser* chooser = context;
    chooser->selected = index;
    view_dispatcher_stop(chooser->dispatcher);
}

static bool back(void* context) {
    SwitchChooser* chooser = context;
    view_dispatcher_stop(chooser->dispatcher);
    return true;
}

static uint32_t show_menu(Gui* gui, uint32_t active) {
    SwitchChooser chooser = {.dispatcher = view_dispatcher_alloc(), .selected = NO_CHOICE};
    Submenu* submenu = submenu_alloc();
    submenu_set_header(submenu, active == STOCK ? "Active: Stock 1688" : "Active: Menu 2.0");
    submenu_add_item(
        submenu,
        active == STOCK ? "Stock 1688 [active]" : "Install Stock",
        STOCK,
        choose,
        &chooser);
    submenu_add_item(
        submenu,
        active == MENU2 ? "Menu 2.0 [active]" : "Install Menu 2.0",
        MENU2,
        choose,
        &chooser);
    submenu_set_selected_item(submenu, active == STOCK ? MENU2 : STOCK);
    view_dispatcher_set_event_callback_context(chooser.dispatcher, &chooser);
    view_dispatcher_set_navigation_event_callback(chooser.dispatcher, back);
    view_dispatcher_add_view(chooser.dispatcher, 0, submenu_get_view(submenu));
    view_dispatcher_attach_to_gui(chooser.dispatcher, gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_switch_to_view(chooser.dispatcher, 0);
    view_dispatcher_run(chooser.dispatcher);
    view_dispatcher_remove_view(chooser.dispatcher, 0);
    view_dispatcher_free(chooser.dispatcher);
    submenu_free(submenu);
    return chooser.selected;
}

static void explain(DialogsApp* dialogs, const char* title, const char* text) {
    DialogMessage* dialog = dialog_message_alloc();
    dialog_message_set_header(dialog, title, 64, 3, AlignCenter, AlignTop);
    dialog_message_set_text(dialog, text, 64, 30, AlignCenter, AlignCenter);
    dialog_message_set_buttons(dialog, NULL, "OK", NULL);
    dialog_message_show(dialogs, dialog);
    dialog_message_free(dialog);
}

static uint32_t identify_firmware(const Version* version) {
    if(!version || strcmp(version_get_githash(version), "9d2de5d5") != 0 ||
       strcmp(version_get_firmware_origin(version), "Unleashed") != 0)
        return NO_CHOICE;
    const char* branch = version_get_gitbranch(version);
    const char* release = version_get_version(version);
    if(strcmp(release, "1688") == 0 && strcmp(branch, "dev-cfw") == 0) return STOCK;
    if(strcmp(release, "1688-m2s") == 0 && strcmp(branch, "m2-local") == 0) return MENU2;
    return NO_CHOICE;
}

static const char* preflight(Storage* storage) {
    if(furi_hal_rtc_get_boot_mode() != FuriHalRtcBootModeNormal) return "Update already pending.";
    if(storage_sd_status(storage) != FSE_OK) return "Insert the prepared\nmicroSD card.";
    if((STM32WB55_FLASH_SFR & 0xffu) < MIN_SFSA)
        return "Flash layout differs.\nUpdate not started.";
    PowerInfo info = {0};
    Power* power = furi_record_open(RECORD_POWER);
    power_get_info(power, &info);
    furi_record_close(RECORD_POWER);
    if(!info.gauge_is_ok || info.is_shutdown_requested || info.charge < MIN_BATTERY)
        return "Charge battery to 50%+\nand try again.";
    uint64_t available = 0;
    if(storage_common_fs_info(storage, STORAGE_INT_PATH_PREFIX, NULL, &available) != FSE_OK ||
       available < MIN_INT_FREE)
        return "Need 8 KiB free in\ninternal storage.";
    if(storage_common_fs_info(storage, STORAGE_EXT_PATH_PREFIX, NULL, &available) != FSE_OK ||
       available < MIN_SD_FREE)
        return "Need 16 MiB free\non microSD.";
    return NULL;
}

static bool io_open(void* context, const char* directory, const char* name, uint32_t size) {
    SwitchCheck* check = context;
    char path[96];
    const int length = snprintf(path, sizeof(path), "%s/%s", directory, name);
    if(length < 0 || (size_t)length >= sizeof(path) ||
       !storage_file_open(check->file, path, FSAM_READ, FSOM_OPEN_EXISTING))
        return false;
    if(storage_file_size(check->file) == size) return true;
    storage_file_close(check->file);
    return false;
}

static size_t io_read(void* context, uint8_t* buffer, size_t size) {
    SwitchCheck* check = context;
    const size_t bytes = storage_file_read(check->file, buffer, size);
    return storage_file_get_error(check->file) == FSE_OK ? bytes : SIZE_MAX;
}

static void io_close(void* context) {
    SwitchCheck* check = context;
    storage_file_close(check->file);
}

static void draw(Canvas* canvas, void* context) {
    SwitchCheck* check = context;
    const unsigned progress = atomic_load_explicit(&check->displayed, memory_order_relaxed);
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 64, 16, AlignCenter, AlignCenter, "Checking both images");
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str_aligned(canvas, 64, 32, AlignCenter, AlignCenter, "Do not remove microSD");
    canvas_draw_frame(canvas, 10, 45, 108, 9);
    if(progress) canvas_draw_box(canvas, 12, 47, progress, 5);
}

static void io_progress(void* context, uint32_t size) {
    SwitchCheck* check = context;
    check->processed += size;
    const unsigned width = (check->processed * 104u) / check->total;
    if(width != atomic_load_explicit(&check->displayed, memory_order_relaxed)) {
        atomic_store_explicit(&check->displayed, width, memory_order_relaxed);
        view_port_update(check->port);
    }
}

static bool
    verify_pair(Gui* gui, Storage* storage, uint32_t target, char* error, size_t error_size) {
    SwitchCheck check = {.file = storage_file_alloc(storage), .port = view_port_alloc()};
    atomic_init(&check.displayed, 0);
    for(size_t p = 0; p < COUNT_OF(packages); ++p)
        for(size_t i = 0; i < SWITCH_FILE_COUNT; ++i)
            check.total += packages[p].files[i].size;
    uint8_t* buffer = malloc(SWITCH_CHUNK);
    if(!buffer) {
        snprintf(error, error_size, "Not enough memory.\nUpdate not started.");
        view_port_free(check.port);
        storage_file_free(check.file);
        return false;
    }
    const SwitchIo io = {io_open, io_read, io_close, io_progress, &check};
    view_port_draw_callback_set(check.port, draw, &check);
    gui_add_view_port(gui, check.port, GuiLayerFullscreen);
    furi_hal_power_insomnia_enter();
    bool verified = true;
    // Check rollback first, then the target last. Nothing is armed or written here.
    for(uint32_t slot = 0; slot < 2 && verified; ++slot) {
        const uint32_t id = slot ? target : (target ^ 1u);
        const SwitchPackage* package = &packages[id];
        for(size_t i = 0; i < SWITCH_FILE_COUNT; ++i) {
            if(!switch_check_file(&io, package->directory, &package->files[i], buffer)) {
                snprintf(
                    error,
                    error_size,
                    "%s: bad or missing\n%s",
                    id == STOCK ? "Stock" : "Menu 2.0",
                    package->files[i].name);
                verified = false;
                break;
            }
        }
    }
    furi_hal_power_insomnia_exit();
    gui_remove_view_port(gui, check.port);
    view_port_free(check.port);
    storage_file_free(check.file);
    free(buffer);
    return verified;
}

int32_t menu_switch_app(void* arg) {
    UNUSED(arg);
    DialogsApp* dialogs = furi_record_open(RECORD_DIALOGS);
    const uint32_t active = identify_firmware(furi_hal_version_get_firmware_version());
    if(furi_hal_version_get_hw_target() != 7 || !furi_hal_version_do_i_belong_here() ||
       active == NO_CHOICE) {
        explain(dialogs, "Not supported", "Requires F7 with the\npaired dev 1688 image.");
    } else {
        Gui* gui = furi_record_open(RECORD_GUI);
        Storage* storage = furi_record_open(RECORD_STORAGE);
        for(;;) {
            const uint32_t target = show_menu(gui, active);
            if(target >= COUNT_OF(packages)) break;
            if(target == active) {
                explain(dialogs, "Already active", "Choose the other image.");
                continue;
            }
            char error[72];
            const char* blocked = preflight(storage);
            if(!blocked && !verify_pair(gui, storage, target, error, sizeof(error)))
                blocked = error;
            if(!blocked) blocked = preflight(storage);
            if(blocked) {
                explain(dialogs, "Not installed", blocked);
                continue;
            }
            // Queue on Loader: UpdaterApp starts only after this foreground FAP exits.
            // The updater's own Install button prepares the update and resets the device.
            Loader* loader = furi_record_open(RECORD_LOADER);
            loader_enqueue_launch(
                loader, "UpdaterApp", packages[target].manifest, LoaderDeferredLaunchFlagGui);
            furi_record_close(RECORD_LOADER);
            break;
        }
        furi_record_close(RECORD_STORAGE);
        furi_record_close(RECORD_GUI);
    }
    furi_record_close(RECORD_DIALOGS);
    return 0;
}
