#pragma once

#include <list>

class WorldObject;
class WorldObjectModification;


class Wrecker
{
public:
    void detectWreckedObjects(std::list<WorldObjectModification>& worldObjectModifications);
    // Also wrecks this object if it is beaten, e.g. by what just split off from it.
    void detectWreckedObject(WorldObject* object);
    std::list<WorldObject*> &wreckedObjects();
    std::list<WorldObject*> &newWreckages();

protected:
    WorldObject* wreckFromObject(WorldObject* object);

    std::list<WorldObject*> m_wreckedObjects;
    std::list<WorldObject*> m_newWreckages;

};

