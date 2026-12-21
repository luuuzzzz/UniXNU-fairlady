// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Fairlady v56: minimal read-only IOKit AMFI surface.
 *
 * launchd_cache_loader (pid 23 in v55) asks IORegistry for an
 * AppleMobileFileIntegrity IOService and calls selector 6 with
 * scalarInput[0]=1 and a 20-byte cdhash.  annibale XNU only registers the
 * in-kernel miniamfi interface, so that lookup fails before any trust-cache
 * membership check.  This publishes the exact read-only query using the
 * existing firmware-pinned v33 trustcache bundle in /chosen/memory-map;
 * it does not add trust entries, bypass code signing or weaken any gate.
 */
#if defined(XNU_FAIRLADY_AMFI) && XNU_FAIRLADY_AMFI
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSData.h>
#include <machine/machine_routines.h>
#include <sys/proc.h>
#include "fairlady_trust_catalog.h"

extern "C" {
extern unsigned long gPhysBase, gPhysSize;
void fairlady_live_set_substage_label(const char *label);
}

class AppleMobileFileIntegrity : public IOService {
    OSDeclareDefaultStructors(AppleMobileFileIntegrity);
    void *catalog;
    size_t catalogSize;
    struct fltc_view view;
public:
    bool init(OSDictionary *dictionary = NULL) APPLE_KEXT_OVERRIDE;
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    void free(void) APPLE_KEXT_OVERRIDE;
    bool contains(const void *hash, size_t length) const;
};
OSDefineMetaClassAndStructors(AppleMobileFileIntegrity, IOService);

bool AppleMobileFileIntegrity::init(OSDictionary *dictionary) {
    catalog = NULL; catalogSize = 0; bzero(&view, sizeof(view));
    return IOService::init(dictionary);
}

bool AppleMobileFileIntegrity::start(IOService *provider) {
    if (!IOService::start(provider)) return false;
    IORegistryEntry *map = IORegistryEntry::fromPath("/chosen/memory-map", gIODTPlane);
    if (!map) {
        IOLog("FAIRLADY AMFI: no /chosen/memory-map; service not published\n");
        fairlady_live_set_substage_label("S6.28 AMFI NOMAP");
        return false;
    }
    OSData *range = OSDynamicCast(OSData, map->getProperty("TrustCache"));
    uint64_t pair[2] = {0, 0};
    if (range && range->getLength() == sizeof(pair))
        memcpy(pair, range->getBytesNoCopy(), sizeof(pair));
    map->release();
    uint64_t address = pair[0], bytes = pair[1];
    if (bytes < 8 || bytes > FLTC_MAX_BYTES || address < gPhysBase ||
        gPhysSize < bytes || address - gPhysBase > gPhysSize - bytes) {
        IOLog("FAIRLADY AMFI: no bounded trust catalogue pa=0x%llx bytes=%llu\n",
              (unsigned long long)address, (unsigned long long)bytes);
        fairlady_live_set_substage_label("S6.28 AMFI BADTC");
        return false;
    }
    catalog = IOMallocData((size_t)bytes);
    if (!catalog) {
        fairlady_live_set_substage_label("S6.28 AMFI NOMEM");
        return false;
    }
    catalogSize = (size_t)bytes;
    memcpy(catalog, (const void *)ml_static_ptovirt((vm_offset_t)address), catalogSize);
    if (!fltc_validate(catalog, catalogSize, &view) || !view.entries) {
        IOLog("FAIRLADY AMFI: malformed or empty trust catalogue; refused\n");
        fairlady_live_set_substage_label("S6.28 AMFI BADCAT");
        return false;
    }
    setProperty(kIOUserClientClassKey, "AppleMobileFileIntegrityUserClient");
    setProperty("FairladyReadOnlyTrustEntries", view.entries, 32);
    registerService();
    char label[48];
    snprintf(label, sizeof(label), "S6.28 AMFI READY m%u e%u", view.modules, view.entries);
    fairlady_live_set_substage_label(label);
    IOLog("FAIRLADY AMFI: trust catalogue ready; modules=%u entries=%u; read-only selector 6\n",
          view.modules, view.entries);
    return true;
}

void AppleMobileFileIntegrity::free(void) {
    if (catalog) IOFreeData(catalog, catalogSize);
    catalog = NULL; catalogSize = 0; bzero(&view, sizeof(view));
    IOService::free();
}

bool AppleMobileFileIntegrity::contains(const void *hash, size_t length) const {
    return fltc_contains(&view, hash, length) != 0;
}

class AppleMobileFileIntegrityUserClient : public IOUserClient {
    OSDeclareDefaultStructors(AppleMobileFileIntegrityUserClient);
public:
    bool initWithTask(task_t task, void *securityID, UInt32 type) APPLE_KEXT_OVERRIDE;
    IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
    IOReturn exportObjectToClient(task_t task, OSObject *obj, io_object_t *clientObj) APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(AppleMobileFileIntegrityUserClient, IOUserClient);

bool AppleMobileFileIntegrityUserClient::initWithTask(task_t task, void *securityID, UInt32 type) {
    return type == 0 && IOUserClient::initWithTask(task, securityID, type);
}

IOReturn AppleMobileFileIntegrityUserClient::clientClose(void) {
    terminate();
    return kIOReturnSuccess;
}

/* This provider never exports kernel objects to its client.  Override here
 * rather than referencing the unlinked base IOUserClient archive member
 * (annibale bsd/iokit link order), while retaining the full virtual table.
 */
IOReturn AppleMobileFileIntegrityUserClient::exportObjectToClient(task_t task, OSObject *obj, io_object_t *clientObj) {
    (void)task; (void)clientObj;
    if (obj) obj->release();
    return kIOReturnUnsupported;
}

IOReturn AppleMobileFileIntegrityUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) {
    (void)dispatch; (void)target; (void)reference;
    if (selector != 6) return kIOReturnUnsupported;
    /* Verified in launchd_cache_loader: scalar[0]=1; one 20-byte cdhash;
     * no output; kIOReturnSuccess means exact membership in the v33 bundle.
     */
    if (!args || args->scalarInputCount != 1 || !args->scalarInput || args->scalarInput[0] != 1 ||
        args->scalarOutputCount || args->structureOutputSize || args->structureOutputDescriptor)
        return kIOReturnBadArgument;
    uint8_t hash[20];
    if (args->structureInputDescriptor) {
        if (args->structureInputDescriptor->getLength() != sizeof(hash) ||
            args->structureInputDescriptor->readBytes(0, hash, sizeof(hash)) != sizeof(hash))
            return kIOReturnBadArgument;
    } else {
        if (!args->structureInput || args->structureInputSize != sizeof(hash)) return kIOReturnBadArgument;
        memcpy(hash, args->structureInput, sizeof(hash));
    }
    AppleMobileFileIntegrity *provider = OSDynamicCast(AppleMobileFileIntegrity, getProvider());
    if (!provider) return kIOReturnNotReady;
    bool found = provider->contains(hash, sizeof(hash));
    static uint32_t logged;
    if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 64) {
        char name[32];
        proc_selfname(name, sizeof(name));
        IOLog("FAIRLADY AMFI: %s selector 6 catalogue match=%u\n", name, found ? 1 : 0);
        char label[48];
        snprintf(label, sizeof(label), "S6.28 AMFI Q6 %.20s %u", name, found ? 1 : 0);
        fairlady_live_set_substage_label(label);
    }
    return found ? kIOReturnSuccess : kIOReturnNotFound;
}
#endif
