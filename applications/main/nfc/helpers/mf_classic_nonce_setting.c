#include "mf_classic_nonce_setting.h"

#include <furi.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define TAG "MfClassicNonce"

#define MF_CLASSIC_NONCE_SETTING_PATH    EXT_PATH("nfc/.mfc_nonce.settings")
#define MF_CLASSIC_NONCE_SETTING_MAGIC   (0x4E)
#define MF_CLASSIC_NONCE_SETTING_VERSION (1)

// On-disk layout: any change needs a new VERSION. The padding is spelled out so a new byte-sized
// field cannot slip into it unnoticed by the size check
typedef struct {
    uint32_t static_nonce;
    uint8_t mode;
    uint8_t reserved[3];
} MfClassicNonceSettingFile;

// Each name fits a VariableItemList value (37 px)
static const char* const mf_classic_nonce_setting_mode_names[] = {
    [MfClassicListenerNonceModeHard] = "Hard",
    [MfClassicListenerNonceModeWeak] = "Weak",
    [MfClassicListenerNonceModeStatic] = "Static",
    [MfClassicListenerNonceModeStaticEncrypted] = "Stat enc",
};
_Static_assert(
    COUNT_OF(mf_classic_nonce_setting_mode_names) == MfClassicListenerNonceModeNum,
    "Every nonce mode needs a name");
// The file stores the raw value: reordering the enum would change what saved settings mean
_Static_assert(
    MfClassicListenerNonceModeHard == 0 && MfClassicListenerNonceModeWeak == 1 &&
        MfClassicListenerNonceModeStatic == 2 && MfClassicListenerNonceModeStaticEncrypted == 3,
    "Nonce mode values are stored in the settings file");

void mf_classic_nonce_setting_load(MfClassicNonceSetting* setting) {
    furi_check(setting);
    setting->mode = MfClassicListenerNonceModeHard;
    setting->static_nonce = MF_CLASSIC_NONCE_SETTING_STATIC_DEFAULT;

    // Stat first: no file is the normal state and saved_struct_load() logs it at E.
    // storage_file_exists() would also hide an SD that is not there
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const FS_Error stat = storage_common_stat(storage, MF_CLASSIC_NONCE_SETTING_PATH, NULL);
    furi_record_close(RECORD_STORAGE);

    if(stat == FSE_NOT_EXIST) return;
    if(stat != FSE_OK) {
        FURI_LOG_W(
            TAG,
            "%s unreachable (%s), using Hard",
            MF_CLASSIC_NONCE_SETTING_PATH,
            storage_error_get_desc(stat));
        return;
    }

    MfClassicNonceSettingFile file = {};
    if(!saved_struct_load(
           MF_CLASSIC_NONCE_SETTING_PATH,
           &file,
           sizeof(file),
           MF_CLASSIC_NONCE_SETTING_MAGIC,
           MF_CLASSIC_NONCE_SETTING_VERSION)) {
        // saved_struct logged the cause
        FURI_LOG_W(TAG, "%s unusable, using Hard", MF_CLASSIC_NONCE_SETTING_PATH);
        return;
    }
    setting->static_nonce = file.static_nonce;
    // A newer firmware may add modes without a new version
    if(file.mode >= MfClassicListenerNonceModeNum) {
        FURI_LOG_W(TAG, "Unknown mode %u, using Hard", file.mode);
        return;
    }
    setting->mode = file.mode;
}

bool mf_classic_nonce_setting_save(const MfClassicNonceSetting* setting) {
    furi_check(setting);
    furi_check(setting->mode < MfClassicListenerNonceModeNum);

    const MfClassicNonceSettingFile file = {
        .static_nonce = setting->static_nonce,
        .mode = setting->mode,
    };
    return saved_struct_save(
        MF_CLASSIC_NONCE_SETTING_PATH,
        &file,
        sizeof(file),
        MF_CLASSIC_NONCE_SETTING_MAGIC,
        MF_CLASSIC_NONCE_SETTING_VERSION);
}

const char* mf_classic_nonce_setting_mode_name(MfClassicListenerNonceMode mode) {
    furi_check(mode < MfClassicListenerNonceModeNum);
    return mf_classic_nonce_setting_mode_names[mode];
}

MfClassicListenerNonceMode mf_classic_nonce_setting_apply(NfcListener* listener) {
    MfClassicNonceSetting setting;
    mf_classic_nonce_setting_load(&setting);

    // Info, not debug: the one trace of the mode in a release build's log
    FURI_LOG_I(
        TAG,
        "Emulating with %s nonces (static %08lX)",
        mf_classic_nonce_setting_mode_name(setting.mode),
        setting.static_nonce);

    mf_classic_listener_set_nonce_mode(
        nfc_listener_get_instance(listener, NfcProtocolMfClassic),
        setting.mode,
        setting.static_nonce);
    return setting.mode;
}
