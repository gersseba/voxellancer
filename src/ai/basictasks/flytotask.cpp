#include "flytotask.h"

#include "worldobject/ship.h"
#include "ai/boardcomputer.h"
#include "utils/simplewayfind.h"
#include "utils/flightplane.h"


FlyToTask::FlyToTask(BoardComputer* boardComputer) :
    AiTask(boardComputer),
    m_targetPoint(FlightPlane::project(boardComputer->worldObject()->position())),
    m_targetUp(0, 1, 0),
    m_minDistance(1.0f)
{
}

void FlyToTask::setTargetPoint(const glm::vec3& point, const glm::vec3&) {
    m_targetPoint = FlightPlane::project(point);
    m_targetUp = glm::vec3(0, 1, 0);
}

void FlyToTask::update(float deltaSec) {
    glm::vec3 currentTargetPoint = SimpleWayfind::calculateTravelPoint(*boardComputer()->worldObject(), m_targetPoint);
    glm::vec3 facingPoint = currentTargetPoint;
    facingPoint.y = boardComputer()->worldObject()->position().y;
    boardComputer()->rotateTo(facingPoint, m_targetUp);
    boardComputer()->moveTo(currentTargetPoint);
}

bool FlyToTask::isFinished() {
    return glm::length(boardComputer()->worldObject()->position() - m_targetPoint) < m_minDistance;
}

