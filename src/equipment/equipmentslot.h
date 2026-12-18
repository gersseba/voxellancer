#pragma once

#include <map>
#include <list>
#include <string>

#include "utils/observable.h"


class WorldObjectComponents;

/**
 * Base class for everything on a worldobject that behaves like a slot
 * that can be (or cannot) be equipped with equipment
 */
class EquipmentSlot : public Observable {
public:
    EquipmentSlot(WorldObjectComponents* components, int group);
    virtual ~EquipmentSlot();

    std::list<std::string> mountables() const;

    bool mountable(const std::string& name) const;
    void setMountable(const std::string& name, bool mountable);
    // A slot that lists no mountables takes any equipment; the game mode decides what a ship may carry.
    bool unrestricted() const;
    void setUnrestricted(bool unrestricted);

    WorldObjectComponents* components();
    const WorldObjectComponents* components() const;

    int group() const;


protected:
    WorldObjectComponents* m_components;
    std::map<std::string, bool> m_mountables;
    int m_group;
    bool m_unrestricted = false;
};

