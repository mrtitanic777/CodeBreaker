#include "a.h"
void f() { registerEntity(cbjClassOf(typeid(Zombie)), 1); registerEntity(cbjClassOf(typeid(Skeleton)), 2); addMapping(cbjClassOf(typeid(Hidden)), 3); }
Packet* g(int id) { return (Packet*)classes[id]->newInstance(); }
