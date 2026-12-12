#include "mf_classic_nonce_setting.h"

#include <furi.h>
#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define MF_CLASSIC_NONCE_SETTING_PATH    EXT_PATH("nfc/.mfc_nonce.settings")
#define MF_CLASSIC_NONCE_SETTING_MAGIC   (0x4E)
#define MF_CLASSIC_NONCE_SETTING_VERSION (1)

// The file layout, private: a field added here needs a new version
typedef struct {
    uint32_t static_nonce;
    uint8_t mode;
} MfClassicNonceSettingFile;

static const char* const mf_classic_nonce_setting_mode_names[MfClassicListenerNonceModeNum] = {
    [MfClassicListenerNonceModeHard] = "Hard",
    [MfClassicListenerNonceModeWeak] = "Weak",
    [MfClassicListenerNonceModeStatic] = "Static",
    [MfClassicListenerNonceModeStaticEncrypted] = "Static enc",
};

void mf_classic_nonce_setting_load(MfClassicNonceSetting* setting) {
    furi_check(setting);
    setting->mode = MfClassicListenerNonceModeHard;
    setting->static_nonce = MF_CLASSIC_NONCE_SETTING_STATIC_DEFAULT;

    // Most users never set it: a missing file must not log a load error
    Storage* storage = furi_record_open(RECORD_STORAGE);
    const bool exists = storage_file_exists(storage, MF_CLASSIC_NONCE_SETTING_PATH);
    furi_record_close(RECORD_STORAGE);

    MfClassicNonceSettingFile file = {};
    if(exists &&
       saved_struct_load(
           MF_CLASSIC_NONCE_SETTING_PATH,
           &file,
           sizeof(file),
           MF_CLASSIC_NONCE_SETTING_MAGIC,
           MF_CLASSIC_NONCE_SETTING_VERSION) &&
       file.mode < MfClassicListenerNonceModeNum) {
        setting->mode = file.mode;
        setting->static_nonce = file.static_nonce;
    }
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

    mf_classic_listener_set_nonce_mode(
        nfc_listener_get_instance(listener, NfcProtocolMfClassic),
        setting.mode,
        setting.static_nonce);
    return setting.mode;
}
