#include <bandit/bandit.h>

#include "campaign/contracts/ui/shippreview.h"

using namespace bandit;

go_bandit([]() {
    describe("Ship structure preview", []() {
        it("finds missing cells from the authored hull on the first damaged snapshot", []() {
            const std::vector<glm::ivec3> hull{{0,0,0},{1,0,0},{2,0,0}};
            voxellancer::protocol::EntityVoxelState surviving;
            surviving.cell = hull[1];
            surviving.hp = 0.1f;
            const auto missing = missingShipVoxels(hull,{surviving});
            AssertThat(missing.size(),Equals(std::size_t(2)));
            AssertThat(missing[0] == hull[0],IsTrue());
            AssertThat(missing[1] == hull[2],IsTrue());
        });

        it("clears repaired ghosts and does not treat HP loss or extra cells as missing structure", []() {
            const std::vector<glm::ivec3> hull{{0,0,0},{1,0,0}};
            std::vector<voxellancer::protocol::EntityVoxelState> current(1);
            current[0].cell = hull[0];
            AssertThat(missingShipVoxels(hull,current).size(),Equals(std::size_t(1)));
            current.push_back({hull[1]});
            current.push_back({glm::ivec3(9)});
            current[0].hp = 0.25f;
            AssertThat(missingShipVoxels(hull,current).empty(),IsTrue());
        });
    });
});
