#include "directsuicidetask.h"

#include "ai/boardcomputer.h"

#include "utils/geometryhelper.h"
#include "physics/physics.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"


DirectSuicideTask::DirectSuicideTask(BoardComputer* boardComputer, WorldObject* target, gear::Mod seeker) :
    AiTask(boardComputer),
    m_target(target ? makeHandle(target) : Handle<WorldObject>()),
    m_seeker(seeker)
{
}

glm::vec3 DirectSuicideTask::aimPoint(float seconds) {
    const auto transform = m_target->physics().projectedTransformIn(seconds);
    if (gear::seeksModule(m_seeker)) {
        if (!m_module || !m_target->voxel(*m_module))
            m_module = m_target->components().nearestModule(m_seeker, boardComputer()->worldObject()->position());
        if (m_module) return transform.applyTo(glm::vec3(*m_module));
    }
    return transform.position();
}

void DirectSuicideTask::setTarget(WorldObject* target) {
    m_target = (target ? makeHandle(target) : Handle<WorldObject>());
    m_module.reset();
}

void DirectSuicideTask::update(float deltaSec) {
    WorldObject* worldObject = boardComputer()->worldObject();

    if (m_target.valid()) {
        glm::vec3 targetPoint = aimPoint(0.1f);
        boardComputer()->rotateTo(targetPoint);
        glm::vec3 targetDirection = glm::inverse(worldObject->transform().orientation()) * (targetPoint - worldObject->transform().position());
        float angle = GeometryHelper::angleBetween(glm::vec3(0, 0, -1), targetDirection);

        if (angle < glm::radians(15.0f)) {
            boardComputer()->moveTo(targetPoint, false);
        } else {
            boardComputer()->moveTo(worldObject->transform().position() + worldObject->transform().orientation() * (glm::vec3(0, 0, -70)), true);
        }
    } else {
        boardComputer()->moveTo(worldObject->transform().position() + worldObject->transform().orientation() * (glm::vec3(0, 0, -100)), false);
    }
}


