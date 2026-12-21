// SPDX-License-Identifier: BSD-2-Clause-Patent
// FAIRLADY XNU V46 NATIVEUFS_MEDIA:
// Publish one minimal IOMedia per verified NativeUfs root window. The annibale
// kernel already defines a minimal IOMedia class (AnnibaleBT.cpp) and has no
// IOStorageFamily IOBlockStorageDriver; this subclass links against that
// existing IOMedia metaclass instead of introducing a conflicting definition.
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>

class IOMedia : public IOService {
  OSDeclareDefaultStructors (IOMedia)
};

class NativeUfsMedia : public IOMedia {
  OSDeclareDefaultStructors (NativeUfsMedia)
};

OSDefineMetaClassAndStructors (NativeUfsMedia, IOMedia)

static bool setMediaString (IOService *service, const char *key, const char *value)
{
  OSString *string = OSString::withCString (value);
  if (!string) return false;
  bool ok = service->setProperty (key, string);
  string->release ();
  return ok;
}

static bool setMediaNumber (IOService *service, const char *key, UInt64 value, unsigned bits)
{
  OSNumber *number = OSNumber::withNumber (value, bits);
  if (!number) return false;
  bool ok = service->setProperty (key, number);
  number->release ();
  return ok;
}

// Create, attach, start and register one minimal IOMedia object under `parent`.
// NativeUfsBlock uses it for its read-only signed root windows; NativeRamBlock
// v54 uses the same class for its writable APFS Data disk.
extern "C" IOService *fairlady_media_publish (IOService *parent, const char *bsdName,
    const char *volumeName, const char *uuid, uint64_t sizeBytes, uint32_t bmajor,
    uint32_t bminor, const char *roleName, bool writable, bool whole)
{
  if (!parent || !bsdName || !bsdName[0] || !volumeName || !uuid || !uuid[0] || !sizeBytes ||
      !roleName || !roleName[0]) {
    return nullptr;
  }
  NativeUfsMedia *media = OSTypeAlloc (NativeUfsMedia);
  if (!media) return nullptr;
  if (!media->init ()) {
    media->release ();
    return nullptr;
  }
  bool properties = true;
  properties = properties && setMediaString (media, kIOBSDNameKey, bsdName);
  properties = properties && setMediaNumber (media, kIOBSDMajorKey, bmajor, 32);
  properties = properties && setMediaNumber (media, kIOBSDMinorKey, bminor, 32);
  properties = properties && setMediaString (media, "Content", "Apple_APFS_Volume");
  properties = properties && setMediaString (media, "Content Hint", "Apple_APFS_Volume");
  properties = properties && setMediaString (media, "UUID", uuid);
  properties = properties && setMediaString (media, "VolumeUUID", uuid);
  properties = properties && setMediaString (media, "Volume Name", volumeName);
  properties = properties && setMediaString (media, "Role", roleName);
  properties = properties && setMediaString (media, "Role Description", roleName);
  properties = properties && setMediaNumber (media, "Size", sizeBytes, 64);
  properties = properties && setMediaNumber (media, "Block Size", 4096, 32);
  properties = properties && setMediaNumber (media, "Preferred Block Size", 4096, 32);
  if (properties) {
    OSArray *roles = OSArray::withCapacity (1);
    OSString *role = OSString::withCString (roleName);
    if (roles && role && roles->setObject (role)) {
      properties = media->setProperty ("Roles", roles);
    } else {
      properties = false;
    }
    if (role) role->release ();
    if (roles) roles->release ();
  }
  if (!properties) {
    IOLog ("NativeUfs: %s media properties failed\n", bsdName);
    media->release ();
    return nullptr;
  }
  media->setProperty ("Whole", whole);
  media->setProperty ("Writable", writable);
  media->setProperty ("Internal", true);
  media->setProperty ("IOBuiltin", true);
  media->setProperty ("Leaf", true);
  media->setProperty ("Open", true);
  if (!media->attach (parent)) {
    IOLog ("NativeUfs: %s media attach failed\n", bsdName);
    media->release ();
    return nullptr;
  }
  media->setName (bsdName);
  (void) media->attachToParent (parent, gIODTPlane);
  if (!media->start (parent)) {
    IOLog ("NativeUfs: %s media start failed\n", bsdName);
    media->detach (parent);
    media->release ();
    return nullptr;
  }
  media->registerService ();
  const char *parentName = parent->getName ();
  IOLog ("NativeUfs: published IOMedia %s %s uuid=%s size=%llu parent=%s role=%s writable=%d\n",
         bsdName, volumeName, uuid, static_cast<unsigned long long> (sizeBytes),
         parentName ? parentName : "-", roleName, writable ? 1 : 0);
  return media;
}

// Create, attach, start and register one read-only media object whose parent is
// the NativeUfsBlock that serves the signed window. Returns the service with
// its initial owner reference retained for boot lifetime (one per window).
extern "C" IOService *native_ufs_media_publish (IOService *parent, const char *bsdName,
    const char *volumeName, const char *uuid, uint64_t sizeBytes, uint32_t bmajor,
    uint32_t bminor)
{
  return fairlady_media_publish (parent, bsdName, volumeName, uuid, sizeBytes, bmajor,
      bminor, "System", false, false);
}