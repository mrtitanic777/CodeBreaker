/* CbObjectTypes.h: the one registry of object types (RULES.md, rules 7 and 8). Each type is defined once,
   with the component that owns it; only the owner registers it with ObRegisterObjectType. */
#ifndef CB_OBJECT_TYPES_H
#define CB_OBJECT_TYPES_H

#define CB_OBJECT_TYPE_DIRECTORY "Directory"   /* owner: Core.dll */
#define CB_OBJECT_TYPE_OBJECT_TYPE "ObjectType" /* owner: Core.dll */
#define CB_OBJECT_TYPE_DRIVER "Driver"         /* owner: Core.dll */
#define CB_OBJECT_TYPE_SUBSYSTEM "Subsystem"   /* owner: Core.dll */
#define CB_OBJECT_TYPE_MODULE "Module"         /* owner: Core.dll */
#define CB_OBJECT_TYPE_VOLUME "Volume"         /* owner: Core.dll */
#define CB_OBJECT_TYPE_PROGRAM "Program"       /* owner: Core.dll */
#define CB_OBJECT_TYPE_CACHE "Cache"           /* owner: Core.dll */
#define CB_OBJECT_TYPE_KNOWLEDGE "Knowledge"   /* owner: Core.dll */
#define CB_OBJECT_TYPE_MACHINE "Machine"       /* owner: Core.dll */

#endif /* CB_OBJECT_TYPES_H */
