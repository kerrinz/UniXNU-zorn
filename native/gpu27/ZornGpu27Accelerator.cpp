// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pure runtime OSMetaClass subclass of IOAcceleratorES for Redmi K80 (zorn) iOS 27.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSMetaClass.h>
#include <pexpert/pexpert.h>

extern "C" IOReturn native_adreno_new_user_client(IOService *, task_t, void *, UInt32,
                                                  OSDictionary *, IOUserClient **, unsigned);
extern "C" void native_adreno_note_property_read(const char *);

static const OSMetaClass *gAcceleratorParent = nullptr;

class AGXAccelerator : public IOService {
    OSDeclareDefaultStructors(AGXAccelerator)
public:
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           OSDictionary *properties, IOUserClient **handler) APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const OSSymbol *key) const APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const OSString *key) const APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const char *key) const APPLE_KEXT_OVERRIDE;
};

const OSMetaClass *const AGXAccelerator::metaClass = &AGXAccelerator::gMetaClass;
const OSMetaClass *const AGXAccelerator::superClass = &IOService::gMetaClass;
AGXAccelerator::MetaClass AGXAccelerator::gMetaClass;

AGXAccelerator::MetaClass::MetaClass()
    : OSMetaClass("AGXAccelerator", gAcceleratorParent ? gAcceleratorParent : &IOService::gMetaClass,
                  sizeof(AGXAccelerator)) {}

OSObject *AGXAccelerator::MetaClass::alloc() const {
    return new AGXAccelerator;
}

AGXAccelerator::AGXAccelerator(const OSMetaClass *meta) : IOService(meta) {}
AGXAccelerator::AGXAccelerator() : IOService(AGXAccelerator::metaClass) {
    AGXAccelerator::metaClass->instanceConstructed();
}
AGXAccelerator::~AGXAccelerator() {}
void *AGXAccelerator::operator new(size_t size) { return OSObject::operator new(size); }
void AGXAccelerator::operator delete(void *mem, size_t size) { OSObject::operator delete(mem, size); }
const OSMetaClass *AGXAccelerator::getMetaClass() const { return AGXAccelerator::metaClass; }

IOReturn AGXAccelerator::newUserClient(task_t owningTask, void *securityID, UInt32 type,
                                       OSDictionary *properties, IOUserClient **handler) {
    unsigned limit = 0;
    PE_parse_boot_argn("gpu-metal-opens", &limit, sizeof(limit));
    return native_adreno_new_user_client(this, owningTask, securityID, type, properties, handler, limit);
}

OSObject *AGXAccelerator::copyProperty(const OSSymbol *key) const {
    native_adreno_note_property_read(key ? key->getCStringNoCopy() : nullptr);
    return IORegistryEntry::copyProperty(key);
}

OSObject *AGXAccelerator::copyProperty(const OSString *key) const {
    native_adreno_note_property_read(key ? key->getCStringNoCopy() : nullptr);
    return IORegistryEntry::copyProperty(key);
}

OSObject *AGXAccelerator::copyProperty(const char *key) const {
    native_adreno_note_property_read(key);
    return IORegistryEntry::copyProperty(key);
}

extern "C" void zorn_gpu27_accelerator_ctor(void) __asm__("__GLOBAL__sub_I_ZornGpu27Accelerator.cpp");

extern "C" void zorn_gpu27_accelerator_init(const OSMetaClass *parent) {
    static bool done = false;
    if (done) return;
    done = true;
    gAcceleratorParent = parent;
    zorn_gpu27_accelerator_ctor();
}

extern "C" IOService *native_adreno_accelerator_allocate(void) {
    return new AGXAccelerator;
}

extern "C" unsigned native_adreno_accelerator_instance_size(void) {
    return static_cast<unsigned>(sizeof(AGXAccelerator));
}
