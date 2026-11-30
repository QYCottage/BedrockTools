#pragma once

struct ActorEquipmentComponent {
    void* hand;
    void* armorContainer;
};

static_assert(sizeof(ActorEquipmentComponent) == 0x10);
