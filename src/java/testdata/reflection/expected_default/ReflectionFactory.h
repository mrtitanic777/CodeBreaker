// ReflectionFactory.h -- CodeBreaker-generated. Declares the reflection factories so any file can
// construct a registered class by its Class* (replacing Java newInstance()).
#ifndef CBJ_REFLECTION_FACTORY_H
#define CBJ_REFLECTION_FACTORY_H

class Class; class Packet;
Packet* Reg_createByReflection(Class* c);

#endif // CBJ_REFLECTION_FACTORY_H
