#include <bandit/bandit.h>

#include "ui/mainmenustate.h"
#include "ui/scenariomenu.h"

using namespace bandit;

go_bandit([]() {
    describe("Main menu session gating", []() {
        it("blocks resuming until a session has started", []() {
            MainMenuState menu;
            AssertThat(menu.resume(), Equals(false));
            AssertThat(menu.visible(), Equals(true));
            menu.startConquest();
            AssertThat(menu.visible(), Equals(false));
        });

        it("resumes the existing session without starting it again", []() {
            MainMenuState menu;
            menu.startConquest();
            menu.show();
            menu.settings();
            menu.show();
            AssertThat(menu.resume(), Equals(true));
            AssertThat(menu.visible(), Equals(false));
        });

        it("keeps the settings page when no session is active", []() {
            MainMenuState menu;
            menu.settings();
            AssertThat(menu.resume(), Equals(false));
            AssertThat(menu.page() == MainMenuState::Page::Settings, Equals(true));
        });

        it("allows local scenarios and resumes them after returning to the menu", []() {
            MainMenuState menu;
            menu.scenarios();
            AssertThat(menu.page() == MainMenuState::Page::Scenarios, Equals(true));
            menu.startScenario();
            AssertThat(menu.visible(), Equals(false));
            menu.show();
            AssertThat(menu.resume(), Equals(true));
            AssertThat(menu.visible(), Equals(false));
        });

        it("exposes the standalone test and legacy scenario IDs", []() {
            const std::array<int, 10> ids{{0,1,2,3,4,5,6,8,9,10}};
            for (std::size_t i = 0; i < ids.size(); ++i) {
                AssertThat(ScenarioMenuEntries[i].id, Equals(ids[i]));
                AssertThat(ScenarioMenuEntries[i].name[0] != '\0', Equals(true));
            }
        });
    });
});
