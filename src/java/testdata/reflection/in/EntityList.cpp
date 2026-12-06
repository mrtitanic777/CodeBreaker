#include "stdafx.h"
#include "EntityList.h"
#include "EntityPig.h"

void EntityList::registerAll() {
	addMapping(cbjClassOf(typeid(EntityPig)), "Pig", 90);
	addMapping(cbjClassOf(typeid(EntityCow)), "Cow", 92);
	addIdClassMapping(Class(typeid(EntitySheep)), 91);
	addMapping(cbjClassOf(typeid(EntityPig)), "PigAgain", 93);
	addMapping(cbjClassOf(typeid(World)), "NotAnEntity", 1);
	registerHelper(cbjClassOf(typeid(Ignored)));
}

Entity* EntityList::createEntityByName(JavaString var0, World* var1) {
	Entity* var2 = NULL;
	// CBJ-REVIEW[reflection-unsupported]
	var2 = (Entity*)this->stringToClassMapping[var0]->getConstructor((JArrayInit<Class* >(), cbjClassOf(typeid(World)))).newInstance((JArrayInit<JObject >(), var1));
	return var2;
}
