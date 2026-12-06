#include "TileEntity.h"

void TileEntity::init() {
	addMapping(cbjClassOf(typeid(TileEntityFurnace)), "Furnace");
	addMapping(cbjClassOf(typeid(TileEntityChest)), "Chest");
}

TileEntity* TileEntity::createAndLoadEntity(NBTTagCompound* var0) {
	TileEntity* var1 = NULL;
	// CBJ-REVIEW[reflection-unsupported]
	var1 = (TileEntity*)this->entityClass[var2]->newInstance();
	return var1;
}
