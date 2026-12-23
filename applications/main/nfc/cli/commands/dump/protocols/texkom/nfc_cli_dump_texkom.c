#include "nfc_cli_dump_texkom.h"
#include <nfc/protocols/texkom/texkom_poller.h>

NfcCommand nfc_cli_dump_poller_callback_texkom(NfcGenericEvent event, void* context) {
    furi_assert(context);
    furi_assert(event.protocol == NfcProtocolTexkom);
    furi_assert(event.event_data);

    NfcCliDumpContext* instance = context;
    const TexkomPollerEvent* texkom_event = event.event_data;

    if(texkom_event->type != TexkomPollerEventTypeReady) return NfcCommandContinue;

    nfc_device_set_data(
        instance->nfc_device, NfcProtocolTexkom, nfc_poller_get_data(instance->poller));
    instance->result = NfcCliDumpErrorNone;
    furi_semaphore_release(instance->sem_done);

    return NfcCommandStop;
}
