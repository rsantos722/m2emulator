#include "config.h"
#include "console_buffer.h"
#include <cstdlib>
#include <iostream>
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2::frontend;
    GlobalSettings global, decoded;
    const auto defaults=DefaultInputBindings();
    CHECK(global.input_bindings==defaults);
    CHECK(defaults.pads[0][0].key=="Up" && defaults.pads[0][4].key=="Z");
    CHECK(defaults.pads[0][7].key=="Q" && defaults.pads[0][7].alternate_key=="A");
    CHECK(defaults.pads[0][8].alternate_key=="S" && defaults.pads[0][10].alternate_key=="Right Shift");
    CHECK(defaults.pads[1][0].key.empty() && defaults.pads[1][4].gamepad_button=="South");
    CHECK(defaults.jamma[0].key=="5" && defaults.jamma[1].key=="6" && defaults.jamma[3].key=="F3");
    CHECK(defaults.jamma[4].key=="W" && defaults.jamma[13].key=="2");
    global.input_bindings.pads[0][4]={"V","B","North"};
    global.input_bindings.pads[1][0].key="I";
    global.input_bindings.jamma[0].key="7";
    global.crosshair={CrosshairStyle::Circle,24,{0.1f,0.2f,0.3f,0.4f}};
    global.show_crosshair=true;global.control_port_mode=ControlPortMode::Lightgun;global.pad_count=3;
    std::string error;
    CHECK(Deserialize(Serialize(global),decoded,error) && decoded==global);
    CHECK(Deserialize("{}",decoded,error) && decoded.input_bindings==defaults && decoded.crosshair==CrosshairSettings{});
    CHECK(Deserialize("{\"input_bindings\":{}}",decoded,error) && decoded.input_bindings==defaults);
    CHECK(!Deserialize("{\"input_bindings\":{\"pads\":[]}}",decoded,error));
    CHECK(!Deserialize("{\"crosshair\":{\"crosshair_size\":0}}",decoded,error));
    CHECK(!Deserialize("{\"crosshair\":{\"crosshair_style\":\"Unknown\"}}",decoded,error));
    CHECK(!Deserialize("{\"crosshair\":{\"crosshair_color\":[0,0,0,2]}}",decoded,error));
    CHECK(!Deserialize("{\"crosshair\":{\"crosshair_color\":[0,0,0]}}",decoded,error));
    LaunchConfigOverrides advisory,user,restored;
    advisory.input_bindings=defaults;advisory.crosshair=CrosshairSettings{};
    user.input_bindings=global.input_bindings;user.input_bindings->pads[0][4].key="N";
    user.crosshair=CrosshairSettings{CrosshairStyle::Dot,4,{1,0,0,1}};
    user.arcade_lightgun_crosshair=false;
    CHECK(Deserialize(Serialize(user),restored,error) && user==restored);
    CHECK(Deserialize("{}",restored,error) && !restored.input_bindings && !restored.crosshair);
    auto launch=ResolveLaunchConfig(global,HardwarePreset::DevKit16MB);
    CHECK(launch.input_bindings==global.input_bindings && launch.crosshair==global.crosshair);
    CHECK(launch.control_port_mode==global.control_port_mode && launch.pad_count==3);
    launch=ResolveLaunchConfig(global,HardwarePreset::DevKit16MB,advisory);
    CHECK(launch.input_bindings==defaults && launch.crosshair==CrosshairSettings{});
    launch=ResolveLaunchConfig(global,HardwarePreset::DevKit16MB,advisory,user);
    CHECK(launch.input_bindings==*user.input_bindings && launch.crosshair==*user.crosshair && !launch.arcade_lightgun_crosshair);
    CHECK(AsOverrides(launch).input_bindings==user.input_bindings && AsOverrides(launch).crosshair==user.crosshair);

    // Inheritance is per source, including an explicit empty value.
    LaunchConfigOverrides sparse;
    const auto key_id = BindingId(InputGroup::Pad1, 4, 0);
    const auto mouse_id = BindingId(InputGroup::Lightgun, 2, 4);
    sparse.binding_overrides[key_id] = "N";
    sparse.binding_overrides[mouse_id] = "";
    global.input_bindings.pads[0][4].gamepad_button = "East";
    global.input_bindings.flightstick[0].gamepad_button = "Raw axis:-3";
    global.controller_assignments[0] = "joystick/serial/test";
    global.controller_assignments[1] = "none";
    CHECK(Deserialize(Serialize(global), decoded, error) && decoded == global);
    CHECK(Deserialize(Serialize(sparse), restored, error) && restored == sparse);
    launch = ResolveLaunchConfig(global, HardwarePreset::KonamiArcade, {}, restored);
    CHECK(launch.input_bindings.pads[0][4].key == "N");
    CHECK(launch.input_bindings.pads[0][4].gamepad_button == "East");
    CHECK(launch.input_bindings.lightgun[2].mouse.empty());
    CHECK(launch.input_bindings.flightstick[0].gamepad_button == "Raw axis:-3");
    CHECK(launch.profile_bindings == sparse.binding_overrides);
    global.input_bindings.pads[0][4].gamepad_button = "West";
    restored.binding_overrides.erase(mouse_id);
    launch = ResolveLaunchConfig(global, HardwarePreset::KonamiArcade, {}, restored);
    CHECK(launch.input_bindings.pads[0][4].key == "N" && launch.input_bindings.pads[0][4].gamepad_button == "West");
    CHECK(launch.input_bindings.lightgun[2].mouse == "Left");
    CHECK(!Deserialize("{\"binding_overrides\":{\"pad1.4.key\":42}}", restored, error));

    // A legacy two-pad profile still loads with the old values and the new defaults.
    const std::string old_pad = R"([{}, {}, {}, {}, {"key":"V"}, {}, {}, {}, {}, {}, {}])";
    CHECK(Deserialize("{\"input_bindings\":{\"pads\":[" + old_pad + "," + old_pad + "]}}", restored, error));
    launch = ResolveLaunchConfig(GlobalSettings{}, HardwarePreset::FZ35S, {}, restored);
    CHECK(launch.input_bindings.pads[0][4].key == "V" && launch.profile_bindings.at(key_id) == "V");
    CHECK(launch.input_bindings.pads[7][4].gamepad_button == "South");
    CHECK(launch.input_bindings.pads[0][0].alternate_controller == "Axis:-lefty");
    // Two independent lightguns. Gun 1 keeps the mouse; gun 2 defaults to its player's right stick.
    CHECK(defaults.lightgun[0].gamepad_button == "Mouse X" && defaults.lightgun[2].mouse == "Left");
    CHECK(defaults.lightgun2[0].gamepad_button == "Axis:+rightx" && defaults.lightgun2[1].gamepad_button == "Axis:+righty");
    CHECK(defaults.lightgun2[2].alternate_controller == "Axis:+righttrigger" && defaults.lightgun2[2].mouse.empty());
    CHECK(BindingId(InputGroup::Lightgun2, 3, 0) == "lightgun2.3.key");
    CHECK(IsAxis(InputGroup::Lightgun2, 1) && !IsAxis(InputGroup::Lightgun2, 2));
    CHECK(ControlNames(InputGroup::Lightgun2).size() == defaults.lightgun2.size());
    {
        GlobalSettings guns, guns_back;
        guns.input_bindings.lightgun2[2].key = "K";
        std::string gun_error;
        CHECK(Deserialize(Serialize(guns), guns_back, gun_error) && guns_back.input_bindings.lightgun2[2].key == "K");
        // Settings saved before the split stored a fifth "aim second gun" modifier.
        const std::string legacy = R"({"input_bindings":{"lightgun":[
            {"gamepad_button":"Mouse X"},{"gamepad_button":"Mouse Y"},{"key":"J"},{"mouse":"Right"},
            {"key":"Left Shift"}]}})";
        GlobalSettings old;
        CHECK(Deserialize(legacy, old, gun_error) && old.input_bindings.lightgun[2].key == "J");
        CHECK(old.input_bindings.lightgun2 == defaults.lightgun2);
    }
    CHECK((PointerAxis("Mouse X") == std::pair<std::size_t, bool>(0, false)));
    CHECK((PointerAxis("Mouse Y") == std::pair<std::size_t, bool>(0, true)));
    CHECK((PointerAxis("Mouse 2 X") == std::pair<std::size_t, bool>(1, false)));
    CHECK(!PointerAxis("Mouse 0 X") && !PointerAxis("Mouse Z") && !PointerAxis("Axis:+rightx") && !PointerAxis("Mouse 2X"));
    ConsoleBuffer buffer(3);
    buffer.AppendChunk("one\r");buffer.AppendChunk("\ntw");buffer.AppendChunk("o\nthree");
    CHECK(buffer.Lines().size()==3 && buffer.Lines()[1]=="two" && buffer.FullText()=="one\ntwo\nthree");
    buffer.AppendChunk("\nfour\r\nfive\n");
    CHECK(buffer.Lines().size()==3 && buffer.Lines().front()=="three" && buffer.FullText()=="three\nfour\nfive\n");
    buffer.AppendChunk("\n");CHECK(buffer.FullText()=="four\nfive\n\n");
    buffer.Clear();CHECK(buffer.Lines().empty() && buffer.FullText().empty());
    buffer.AppendChunk("\r\n\rhello");CHECK(buffer.FullText()=="\n\nhello");
    ConsoleBuffer bounded(2,4);bounded.AppendChunk("abcdefghijkl");
    CHECK(bounded.Lines().size()==2 && bounded.FullText()=="efgh\nijkl");
    ConsoleBuffer zero(0);zero.AppendChunk("a\nb");CHECK(zero.Lines().size()==1);
    CommandHistory history(2);
    CHECK(history.PrevCommand().empty() && history.NextCommand().empty());
    history.PushCommand("one");history.PushCommand("two");history.PushCommand("three");
    CHECK(history.PrevCommand("draft")=="three");CHECK(history.PrevCommand()=="two");
    CHECK(history.PrevCommand()=="two");CHECK(history.NextCommand()=="three");
    CHECK(history.NextCommand()=="draft" && history.NextCommand()=="draft");
    history.PushCommand("three");history.PushCommand("");
    CHECK(history.PrevCommand()=="three" && history.PrevCommand()=="two");
    return EXIT_SUCCESS;
}
