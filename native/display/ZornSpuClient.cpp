// SPDX-License-Identifier: BSD-2-Clause-Patent
// AppleSPULib orientation commands adapted from UniXNU-fuxi 0117102.
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>

extern "C" int zorn_orientation_last(uint8_t reply[9]);
extern "C" void zorn_orientation_replay(void);

class ZornSpuClient : public IOUserClient {
    OSDeclareDefaultStructors(ZornSpuClient)
public:
    IOReturn clientClose() override {
        terminate();
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *, OSObject *, void *) override {
        uint32_t word = 0;
        if (args->structureInput) memcpy(&word, args->structureInput, args->structureInputSize < 4 ? args->structureInputSize : 4);
        const uint32_t room = args->structureOutput ? args->structureOutputSize : 0;
        if (args->structureOutput && args->structureOutputSize) bzero(args->structureOutput, args->structureOutputSize);
        args->scalarOutputCount = 0;
        args->structureOutputSize = 0;
        if (selector < 4 || selector > 6) return kIOReturnUnsupported;
        if (selector == 6) {
            uint8_t last[9];
            if (args->structureInputSize == 1 && room >= 10 && zorn_orientation_last(last)) {
                uint8_t *out = (uint8_t *)args->structureOutput;
                out[0] = (uint8_t)word;
                memcpy(out + 1, last, sizeof last);
                args->structureOutputSize = 10;
                static unsigned logged;
                if (!__atomic_exchange_n(&logged, 1u, __ATOMIC_RELAXED))
                    printf("[ZORN27] spu: selector 6 reply cmd=%u orient=%u bytes=10\n", out[0], out[1]);
            }
            zorn_orientation_replay();
        }
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(ZornSpuClient, IOUserClient)

extern "C" IOReturn zorn_spu_client_open(IOService *provider, task_t task, void *security, UInt32 type, OSDictionary *properties,
                                         IOUserClient **handler) {
    ZornSpuClient *client = OSTypeAlloc(ZornSpuClient);
    if (!client) return kIOReturnNoMemory;
    if (!client->initWithTask(task, security, type, properties) || !client->attach(provider)) {client->release(); return kIOReturnError;}
    if (!client->start(provider)) {client->detach(provider); client->release(); return kIOReturnError;}
    printf("[ZORN27] spu: ashd open\n");
    *handler = client;
    return kIOReturnSuccess;
}
