#include "nfc_cli_dump_emv.h"
#include <nfc/protocols/emv/emv_poller.h>

NfcCommand nfc_cli_dump_poller_callback_emv(NfcGenericEvent event, void* context) {
    furi_assert(context);
    furi_assert(event.protocol == NfcProtocolEmv);
    furi_assert(event.event_data);

    NfcCliDumpContext* instance = context;
    const EmvPollerEvent* emv_event = event.event_data;

    NfcCommand command = NfcCommandContinue;

    if(emv_event->type == EmvPollerEventTypeReadSuccess) {
        nfc_device_set_data(
            instance->nfc_device, NfcProtocolEmv, nfc_poller_get_data(instance->poller));
        instance->result = NfcCliDumpErrorNone;
        command = NfcCommandStop;
    } else if(emv_event->type == EmvPollerEventTypeReadFailed) {
        instance->result = NfcCliDumpErrorFailedToRead;
        command = NfcCommandReset;
    }

    if(command == NfcCommandStop) {
        furi_semaphore_release(instance->sem_done);
    }

    return command;
}
