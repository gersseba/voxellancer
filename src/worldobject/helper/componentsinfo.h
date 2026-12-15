#include "utils/observer.h"


class WorldObjectComponents;

class ComponentsInfo : public Observer {
public:
    ComponentsInfo(WorldObjectComponents* worldObject);

    float maxBulletRange() const;
    float maxForwardSpeed() const;

    void updateInfo();

    void updateObserver();

private:
    WorldObjectComponents* m_components;

    void calculateBulletRange();
    void calculateForwardSpeed();

    float m_maxBulletRange;
    float m_maxForwardSpeed;
};
