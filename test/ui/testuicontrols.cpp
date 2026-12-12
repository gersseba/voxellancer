#include <bandit/bandit.h>
#include <limits>

#include "property/property.h"
#include "ui/uicontrols.h"
#include "ui/uifont.h"
#include "ui/uistyle.h"

using namespace bandit;

namespace {
    const glm::vec4 Clip{20, 20, 400, 200};
    const glm::vec2 Viewport{640, 480};

    UiControl button(int id, float y, bool enabled = true) {
        return {id, {20, y, 400, 44}, "Action", enabled};
    }

    UiControl select(int id = 1, float y = 20) {
        auto item = button(id, y);
        item.kind = UiControl::Kind::Select;
        item.options = {{"One"}, {"Unavailable", false}, {"Three"}};
        item.selected = 0;
        return item;
    }

    std::optional<UiAction> click(UiControls& controls, glm::vec2 point) {
        controls.pointerButton(true, point);
        return controls.pointerButton(false, point);
    }
}

go_bandit([]() {
    describe("UI library theme and layout", []() {
        std::string accent, scale, opacity;
        before_each([&]() {
            accent = Property<std::string>("ui.accent", "4DD4E6").get();
            scale = Property<std::string>("ui.scale", "1").get();
            opacity = Property<std::string>("ui.panelOpacity", "0.88").get();
        });
        after_each([&]() {
            Property<std::string>("ui.accent").set(accent);
            Property<std::string>("ui.scale").set(scale);
            Property<std::string>("ui.panelOpacity").set(opacity);
        });

        it("reads live menu preference changes and rejects malformed stored numbers", []() {
            Property<std::string>("ui.accent").set("64D9B3");
            Property<std::string>("ui.scale").set("1.25");
            Property<std::string>("ui.panelOpacity").set("0.6");
            const auto theme = UiTheme::fromProperties();
            AssertThat(theme.accent.g, Equals(217.0f / 255));
            AssertThat(theme.scale, Equals(1.25f));
            AssertThat(theme.panelOpacity, Equals(0.6f));
            Property<std::string>("ui.scale").set("nan");
            AssertThrows(std::invalid_argument, UiTheme::fromProperties());
        });

        it("validates custom accents, scale and opacity without changing semantic colors", []() {
            const auto theme = UiTheme::configured("F5C45A", 1.5f, 0.6f);
            AssertThat(theme.accent.r, Equals(245.0f / 255));
            AssertThat(theme.danger.r, Equals(UiTheme().danger.r));
            for (const std::string color : {"", "#4DD4E6", "GGFFFF", "000000", "0000FF"}) {
                AssertThrows(std::invalid_argument, UiTheme::configured(color, 1, 0.88f));
            }
            for (float scale : {0.74f, 1.51f, std::numeric_limits<float>::quiet_NaN()}) {
                AssertThrows(std::invalid_argument, UiTheme::configured("4DD4E6", scale, 0.88f));
            }
            for (float opacity : {0.59f, 1.01f, std::numeric_limits<float>::infinity()}) {
                AssertThrows(std::invalid_argument, UiTheme::configured("4DD4E6", 1, opacity));
            }
        });

        it("scales geometry and pointer hits together at standard and Retina densities", []() {
            const glm::vec4 bounds{320, 180, 400, 52};
            const UiLayout standard({1280, 800}, 1.5f), retina({2560, 1600}, 1.5f);
            const auto screen = standard.screen(bounds);
            const auto highDpi = retina.screen(bounds);
            AssertThat(screen == highDpi, IsTrue());
            AssertThat(screen.z, Equals(400.0f * 1.5f / 1280));
            for (const auto& layout : {standard, retina}) {
                UiControls controls;
                controls.setItems({{7, bounds, "Test"}}, {0, 0, layout.size().x, layout.size().y}, layout.size());
                const glm::vec2 cursorNormalized(screen.x + screen.z / 2, screen.y + screen.w / 2);
                const auto action = click(controls, layout.logical(cursorNormalized));
                AssertThat(action.has_value(), IsTrue());
                AssertThat(action->id, Equals(7));
                AssertThat(click(controls, layout.logical({screen.x - 0.01f, screen.y})).has_value(), IsFalse());
            }
            AssertThrows(std::invalid_argument, UiLayout(glm::vec2(0, 800)));
        });
    });

    describe("UI library controls", []() {
        it("edits selections transactionally and rejects unsupported or oversized input", []() {
            UiTextInput editor("host", 8);
            editor.move(1);
            editor.move(3, true);
            AssertThat(editor.selectedText(), Equals(std::string("os")));
            AssertThat(editor.insert("ello"), IsTrue());
            AssertThat(editor.value(), Equals(std::string("hellot")));
            AssertThat(editor.insert("xyz"), IsFalse());
            AssertThat(editor.value(), Equals(std::string("hellot")));
            AssertThat(editor.character(0x20ac), IsFalse());
            AssertThat(editor.error().empty(), IsFalse());
            editor.selectAll();
            editor.backspace();
            AssertThat(editor.value().empty(), IsTrue());
            AssertThat(editor.insert("a:b"), IsTrue());
            editor.move(1);
            editor.eraseForward();
            AssertThat(editor.value(), Equals(std::string("ab")));
        });

        it("retains a draft across snapshots and commits or cancels explicitly", []() {
            UiControls controls;
            auto field = button(1, 20);
            field.kind = UiControl::Kind::TextInput;
            field.text = "host";
            controls.setItems({field, button(2, 72)}, Clip, Viewport);
            controls.key(UiKey::Activate);
            controls.textCharacter('1');
            controls.setItems({field, button(2, 72)}, Clip, Viewport);
            AssertThat(controls.textEditor()->value(), Equals(std::string("host1")));
            controls.pointerMove({40, 90});
            AssertThat(controls.focused(), Equals(1));
            const auto committed = controls.key(UiKey::Tab);
            AssertThat(committed.has_value(), IsTrue());
            AssertThat(committed->text, Equals(std::string("host1")));
            AssertThat(controls.focused(), Equals(2));
            controls.focus(1);
            controls.key(UiKey::Activate);
            controls.textCharacter('2');
            controls.key(UiKey::Cancel);
            AssertThat(controls.editingText(), IsFalse());
            controls.key(UiKey::Activate);
            AssertThat(controls.textEditor()->value(), Equals(std::string("host")));
            controls.setItems({button(2, 72)}, Clip, Viewport);
            AssertThat(controls.editingText(), IsFalse());
        });

        it("commits a draft before a different control is clicked", []() {
            UiControls controls;
            auto field = button(1, 20);
            field.kind = UiControl::Kind::TextInput;
            field.text = "host";
            controls.setItems({field, button(2, 72)}, Clip, Viewport);
            controls.key(UiKey::Activate);
            controls.textCharacter('2');
            const auto commit = controls.pointerButton(true, {50, 90});
            AssertThat(commit.has_value(), IsTrue());
            AssertThat(commit->text, Equals(std::string("host2")));
            const auto action = controls.pointerButton(false, {50, 90});
            AssertThat(action.has_value(), IsTrue());
            AssertThat(action->id, Equals(2));
        });

        it("captures a press across snapshots and only activates the same enabled release target", []() {
            UiControls controls;
            const std::vector<UiControl> items{button(1, 20), button(2, 72)};
            controls.setItems(items, Clip, Viewport);
            controls.pointerButton(true, {50, 40});
            controls.setItems(items, Clip, Viewport);
            const auto action = controls.pointerButton(false, {50, 40});
            AssertThat(action.has_value(), IsTrue());
            AssertThat(action->id, Equals(1));
            controls.pointerButton(true, {50, 40});
            AssertThat(controls.pointerButton(false, {50, 90}).has_value(), IsFalse());
            controls.pointerButton(true, {50, 40});
            controls.setItems({button(1, 20, false), button(2, 72)}, Clip, Viewport);
            AssertThat(controls.pointerButton(false, {50, 40}).has_value(), IsFalse());
            AssertThat(controls.focused(), Equals(2));
            AssertThat(click(controls, {50, 40}).has_value(), IsFalse());
        });

        it("wraps keyboard focus, skips disabled rows and emits explicit toggle values", []() {
            UiControls controls;
            auto toggle = button(3, 124);
            toggle.kind = UiControl::Kind::Toggle;
            controls.setItems({button(1, 20), button(2, 72, false), toggle}, Clip, Viewport);
            controls.key(UiKey::Tab);
            AssertThat(controls.focused(), Equals(3));
            AssertThat(controls.key(UiKey::Activate)->value, Equals(1.0f));
            toggle.checked = true;
            controls.setItems({button(1, 20), button(2, 72, false), toggle}, Clip, Viewport);
            AssertThat(controls.key(UiKey::Activate)->value, Equals(0.0f));
            controls.key(UiKey::Down);
            AssertThat(controls.focused(), Equals(1));
            controls.key(UiKey::BackTab);
            AssertThat(controls.focused(), Equals(3));
        });

        it("reveals keyboard focus and shares scroll clipping with hit testing at all menu scales", []() {
            for (float scale : {0.75f, 1.0f, 1.5f}) {
                const UiLayout layout({1280, 720}, scale);
                const auto size = layout.size();
                const glm::vec4 clip{20, 168, 600, size.y - 168 - 76};
                std::vector<UiControl> items;
                for (int i = 0; i < 13; ++i) items.push_back({i, {20, 168 + i * 52.0f, 600, 44}, "Row"});
                UiControls controls;
                controls.setItems(items, clip, size);
                controls.key(UiKey::End);
                const auto last = controls.visibleBounds(12);
                AssertThat(last.y >= clip.y, IsTrue());
                AssertThat(last.y + last.w <= clip.y + clip.w + 0.001f, IsTrue());
                AssertThat(click(controls, {50, clip.y - 1}).has_value(), IsFalse());
                AssertThat(click(controls, {50, last.y + 20})->id, Equals(12));
                controls.scroll(-10000);
                AssertThat(controls.scrollOffset(), Equals(0.0f));
                AssertThat(click(controls, {50, clip.y + 20})->id, Equals(0));
            }
        });

        it("keeps dropdowns on screen and commits only enabled options", []() {
            UiControls controls;
            auto item = select(1, 400);
            item.bounds.x = 500;
            controls.setItems({item}, {0, 0, 640, 480}, Viewport);
            controls.key(UiKey::Activate);
            const auto popup = controls.popupBounds();
            AssertThat(popup.x >= 0 && popup.x + popup.z <= Viewport.x, IsTrue());
            AssertThat(popup.y >= 0 && popup.y + popup.w <= 400, IsTrue());
            controls.key(UiKey::Down);
            const auto action = controls.key(UiKey::Activate);
            AssertThat(action->option, Equals(2));
            AssertThat(controls.items()[0].selected, Equals(0));
            AssertThat(controls.popupOpen(), IsFalse());
            AssertThat(controls.focused(), Equals(1));
        });

        it("keeps the active setting visible when scaling or resizing reduces available space", []() {
            std::vector<UiControl> items;
            for (int i = 0; i < 13; ++i) items.push_back(button(i, 168 + i * 52.0f));
            UiControls controls;
            controls.setItems(items, {20, 168, 400, 556}, {1280, 800});
            controls.focus(9);
            const UiLayout scaledLayout({1280, 800}, 1.5f);
            const auto size = scaledLayout.size();
            const glm::vec4 clip{20, 168, 400, size.y - 168 - 76};
            controls.setItems(items, clip, size);
            const auto active = controls.visibleBounds(9);
            AssertThat(active.y >= clip.y, IsTrue());
            AssertThat(active.y + active.w <= clip.y + clip.w + 0.001f, IsTrue());
            AssertThat(controls.focused(), Equals(9));
        });

        it("dismisses a popup without activating a control underneath or losing field focus", []() {
            UiControls controls;
            controls.setItems({select(), button(2, 176)}, Clip, Viewport);
            controls.key(UiKey::Activate);
            AssertThat(click(controls, {50, 210}).has_value(), IsFalse());
            AssertThat(controls.popupOpen(), IsFalse());
            AssertThat(controls.focused(), Equals(1));
            controls.key(UiKey::Activate);
            controls.key(UiKey::Cancel);
            AssertThat(controls.focused(), Equals(1));
            controls.key(UiKey::Activate);
            controls.key(UiKey::Tab);
            AssertThat(controls.popupOpen(), IsFalse());
            AssertThat(controls.focused(), Equals(2));
        });

        it("requires a matching popup press and release and cancels changed option sets", []() {
            UiControls controls;
            auto item = select();
            controls.setItems({item}, Clip, Viewport);
            controls.key(UiKey::Activate);
            auto popup = controls.popupBounds();
            controls.pointerButton(true, {50, popup.y + 20});
            AssertThat(controls.pointerButton(false, {50, popup.y + 108}).has_value(), IsFalse());
            controls.pointerButton(true, {50, popup.y + 20});
            item.options[0].enabled = false;
            controls.setItems({item}, Clip, Viewport);
            AssertThat(controls.popupOpen(), IsFalse());
            AssertThat(controls.pointerButton(false, {50, popup.y + 20}).has_value(), IsFalse());
        });

        it("scrolls long option lists across snapshots and reveals keyboard choices", []() {
            UiControls controls;
            auto item = select();
            item.options.clear();
            for (int i = 0; i < 12; ++i) item.options.push_back({std::to_string(i)});
            controls.setItems({item}, Clip, Viewport);
            controls.key(UiKey::Activate);
            for (int i = 0; i < 12; ++i) {
                controls.scroll(10);
                controls.setItems({item}, Clip, Viewport);
            }
            auto popup = controls.popupBounds();
            AssertThat(click(controls, {50, popup.y + 20})->option, Equals(2));
            controls.key(UiKey::Activate);
            controls.scroll(10000);
            controls.setItems({item}, Clip, Viewport);
            popup = controls.popupBounds();
            const auto action = click(controls, {50, popup.y + popup.w - 10});
            AssertThat(action->option, Equals(11));
            controls.key(UiKey::Activate);
            controls.key(UiKey::End);
            AssertThat(controls.key(UiKey::Activate)->option, Equals(11));
        });

        it("supports slider capture outside the control, keyboard limits and integer rounding", []() {
            UiControls controls;
            auto slider = button(1, 20);
            slider.kind = UiControl::Kind::Slider;
            slider.range = {"Opacity", 60, 100, 88, true};
            slider.value = 88;
            slider.step = 1;
            controls.setItems({slider}, Clip, Viewport);
            const auto track = controls.sliderTrack(slider);
            const auto start = controls.pointerButton(true, {track.x + track.z * 0.51f, 40});
            AssertThat(start->value, Equals(80.0f));
            controls.setItems({slider}, Clip, Viewport);
            AssertThat(controls.pointerMove({-100, -100})->value, Equals(60.0f));
            AssertThat(controls.pointerButton(false, {10000, 500})->value, Equals(100.0f));
            AssertThat(controls.pointerMove({-100, -100}).has_value(), IsFalse());
            AssertThat(controls.key(UiKey::Left)->value, Equals(87.0f));
            AssertThat(controls.key(UiKey::Home)->value, Equals(60.0f));
            AssertThat(controls.key(UiKey::End)->value, Equals(100.0f));
            AssertThat(click(controls, {50, 40}).has_value(), IsFalse());
        });

        it("drops capture and popup state when controls disappear or a page resets", []() {
            UiControls controls;
            controls.setItems({select()}, Clip, Viewport);
            controls.key(UiKey::Activate);
            controls.setItems({}, Clip, Viewport);
            AssertThat(controls.popupOpen(), IsFalse());
            AssertThat(controls.focused(), Equals(-1));
            AssertThat(controls.key(UiKey::Activate).has_value(), IsFalse());
            controls.setItems({button(1, 20)}, Clip, Viewport);
            controls.pointerButton(true, {50, 40});
            controls.reset();
            controls.setItems({button(1, 20)}, Clip, Viewport);
            AssertThat(controls.pointerButton(false, {50, 40}).has_value(), IsFalse());
        });

        describe("UI library hover tooltips", []() {
            it("delays help, preserves timing across motion and restarts for a new owner or text", []() {
                UiTooltip tooltip;
                tooltip.hover(1, "Helpful text", {50, 50});
                tooltip.update(0.25f);
                AssertThat(tooltip.popup(Viewport).has_value(), IsFalse());
                tooltip.hover(1, "Helpful text", {60, 55});
                tooltip.update(0.25f);
                AssertThat(tooltip.popup(Viewport).has_value(), IsTrue());
                tooltip.hover(2, "Helpful text", {60, 55});
                AssertThat(tooltip.popup(Viewport).has_value(), IsFalse());
                tooltip.update(UiTooltip::Delay);
                tooltip.hover(2, "Changed explanation", {60, 55});
                AssertThat(tooltip.popup(Viewport).has_value(), IsFalse());
                tooltip.update(UiTooltip::Delay);
                tooltip.hover(2, " \t\n", {60, 55});
                AssertThat(tooltip.popup(Viewport).has_value(), IsFalse());
                AssertThrows(std::invalid_argument, tooltip.update(-1));
                AssertThrows(std::invalid_argument, tooltip.update(std::numeric_limits<float>::infinity()));
            });

            it("wraps paragraphs and long words without shrinking text and marks vertical overflow", []() {
                UiTooltip tooltip;
                tooltip.hover(1, "One short line\nA second line", {50, 50});
                tooltip.update(UiTooltip::Delay);
                auto popup = tooltip.popup(Viewport).value();
                AssertThat(popup.lines.size(), Equals(std::size_t(2)));
                AssertThat(popup.lines[0], Equals(std::string("One short line")));
                AssertThat(popup.lines[1], Equals(std::string("A second line")));
                tooltip.hover(1, std::string(200, 'X'), {150, 110});
                tooltip.update(UiTooltip::Delay);
                popup = tooltip.popup({160, 120}).value();
                AssertThat(popup.lines.size() > 1, IsTrue());
                AssertThat(popup.lines.back().substr(popup.lines.back().size() - 3), Equals(std::string("...")));
                for (const auto& line : popup.lines) {
                    AssertThat(UiFont::screenTextWidth(line.size(), UiMetrics::small) + 2 * UiTooltip::Padding <=
                        popup.bounds.z + 0.001f, IsTrue());
                }
                AssertThat(popup.bounds.y + popup.bounds.w <= 120, IsTrue());
            });

            it("keeps help inside each viewport corner at supported menu scales", []() {
                for (float scale : {0.75f, 1.0f, 1.5f}) {
                    const auto size = UiLayout({1280, 720}, scale).size();
                    for (const auto pointer : {glm::vec2(2, 2), glm::vec2(size.x - 2, 2),
                        glm::vec2(2, size.y - 2), size - glm::vec2(2)}) {
                        UiTooltip tooltip;
                        tooltip.hover(1, "A longer explanation that wraps instead of extending off screen.", pointer);
                        tooltip.update(UiTooltip::Delay);
                        const auto b = tooltip.popup(size).value().bounds;
                        AssertThat(b.x >= 8 && b.y >= 8, IsTrue());
                        AssertThat(b.x + b.z <= size.x - 8 && b.y + b.w <= size.y - 8, IsTrue());
                        AssertThat(pointer.x < b.x || pointer.x >= b.x + b.z ||
                            pointer.y < b.y || pointer.y >= b.y + b.w, IsTrue());
                    }
                }
            });

            it("explains disabled controls without focusing or activating them and survives unchanged snapshots", []() {
                UiControls controls;
                auto disabled = button(1, 20, false);
                disabled.tooltip = "Start a game first.";
                const std::vector<UiControl> items{disabled, button(2, 72)};
                controls.setItems(items, Clip, Viewport);
                controls.pointerMove({50, 40});
                controls.update(0.25f);
                controls.setItems(items, Clip, Viewport);
                controls.update(0.25f);
                AssertThat(controls.tooltipPopup().has_value(), IsTrue());
                AssertThat(controls.focused(), Equals(2));
                AssertThat(click(controls, {50, 40}).has_value(), IsFalse());
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                disabled.tooltip = "A different explanation.";
                controls.setItems({disabled, button(2, 72)}, Clip, Viewport);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().value().lines[0], Equals(disabled.tooltip));
                controls.setItems({button(2, 72)}, Clip, Viewport);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
            });

            it("dismisses on leave, navigation, scrolling, page reset and layout changes", []() {
                UiControls controls;
                auto item = button(1, 20);
                item.tooltip = "Some help";
                controls.setItems({item, button(2, 72)}, Clip, Viewport);
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.pointerLeave();
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.key(UiKey::Tab);
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.scroll(20);
                controls.setItems({item, button(2, 72)}, Clip, Viewport);
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.setItems({item, button(2, 72)}, {20, 20, 400, 150}, {640, 400});
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.reset();
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
            });

            it("never overlays an open dropdown or appears during pointer capture", []() {
                UiControls controls;
                auto item = select();
                item.tooltip = "Choose an option.";
                controls.setItems({item}, Clip, Viewport);
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                controls.key(UiKey::Activate);
                controls.pointerMove({50, 40});
                controls.update(UiTooltip::Delay);
                AssertThat(controls.popupOpen(), IsTrue());
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.key(UiKey::Cancel);
                controls.pointerButton(true, {50, 40});
                controls.pointerMove({60, 40});
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
                controls.pointerButton(false, {60, 40});
                controls.update(UiTooltip::Delay);
                AssertThat(controls.tooltipPopup().has_value(), IsFalse());
            });
        });
    });
});
