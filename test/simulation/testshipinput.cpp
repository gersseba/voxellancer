#include <bandit/bandit.h>

#include "simulation/shipinput.h"

using namespace bandit;
using voxellancer::protocol::InputCommand;

go_bandit([]() {
    describe("ship input conversion", []() {
        it("maps both ends of an axis to full power", []() {
            AssertThat(normalizedAxis(32767), Equals(1.0f));
            AssertThat(normalizedAxis(-32768), Equals(-1.0f));
            AssertThat(normalizedAxis(0), Equals(0.0f));
        });

        it("keeps partial input and limits diagonal input to full power", []() {
            InputCommand command;
            command.moveX = 32767;
            command.moveZ = -32768;
            command.aimY = -16384;
            const EngineState state = engineStateFor(command);
            AssertThat(glm::length(state.directional()), EqualsWithDelta(1.0f, 1e-5f));
            AssertThat(state.directional().x, EqualsWithDelta(0.70711f, 1e-4f));
            AssertThat(state.directional().z, EqualsWithDelta(-0.70711f, 1e-4f));
            AssertThat(state.angular().y, EqualsWithDelta(-0.5f, 1e-5f));
        });
    });
});
