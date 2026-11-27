// Native competition test for the bridge.
//
// The bridge composes its controller of the engine's dispatchers and compares them as the engine's greedy
// controller compares its own: an event that is not a decision is forwarded at once, and among the decisions
// the one of the highest reward is dispatched, a tie going to the dispatcher listed first. No kind of decision
// takes precedence over another, so the greedy composition must decide what the engine's greedy controller
// decides, in the same order.
//
// The fixture holds two processes whose decisions stand at the same instant: a decision task whose every
// choice costs something, and a sequential ad hoc subprocess whose entries cost nothing. Listed first, the
// choices would be dispatched first under a precedence; compared, the entries win, so whether an entry is made
// before the choice tells a comparison from a precedence.

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "Controller.h"
#include "composition.h"
#include "Engine.h"
#include "Input.h"
#include "Monitor.h"

using namespace BPMNOS::WASM;
using namespace BPMNOS;
using json = nlohmann::ordered_json;

static std::string readFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    std::cerr << "cannot open " << path << "\n";
    std::exit(2);
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

static void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << "\n";
    std::exit(1);
  }
  std::cerr << "ok: " << message << "\n";
}

// The decisions, in the order the run carries them out. An entry of a child of the ad hoc subprocess is its
// task being entered; the choice is the decision task completing, the engine entering that task by itself.
static std::vector<std::string> decisionsOf(const json& log) {
  std::vector<std::string> sequence;
  for (const auto& entry : log) {
    if (!entry.contains("token")) {
      continue;
    }
    const auto& token = entry["token"];
    std::string nodeId = token.value("nodeId", std::string());
    std::string state = token.value("state", std::string());
    if (((nodeId == "Entry_Task_A" || nodeId == "Entry_Task_B") && state == "ENTERED") ||
        (nodeId == "Choice_Task" && state == "COMPLETED")) {
      sequence.push_back(nodeId);
    }
  }
  return sequence;
}

int main(int argc, char** argv) {
  std::string fixtureDir = (argc > 1) ? argv[1] : "test/fixtures";
  std::string modelXml = readFile(fixtureDir + "/Competing_decisions.bpmn");
  std::string instanceCsv =
    "INSTANCE_ID; NODE_ID; INITIALIZATION\n"
    "Instance_1; Process_Choice;\n"
    "Instance_1; Choice_Task; x := -2\n"
    "Instance_2; Process_Entries;\n";

  // The run through the bridge, under its greedy composition.
  Input input(modelXml);
  input.setInstance(instanceCsv);
  auto monitor = std::make_shared<Monitor>();
  Engine engine(Test::dataProvider(input), Test::greedyController(), monitor);
  engine.advanceTime(std::chrono::milliseconds::zero());

  json bridged = json::array();
  monitor->addObserver([&](const json& entry) { bridged.push_back(entry); });
  engine.run();
  check(!engine.isAlive(), "the bridged run ends without the caller");

  // The same run under the engine's own greedy controller, on a model of its own, an input building its
  // model once.
  Input nativeInput(modelXml);
  nativeInput.setInstance(instanceCsv);
  auto dataProvider = Test::dataProvider(nativeInput);
  Execution::Engine native(dataProvider->getModel());
  Execution::GreedyController controller(std::make_shared<Execution::GuidedEvaluator>());
  controller.connect(&native);
  Execution::Recorder recorder(Execution::Recorder::Config{ .tagged = true });
  recorder.subscribe(&native);
  native.run(dataProvider->createScenario());

  auto ours = decisionsOf(bridged);
  auto theirs = decisionsOf(recorder.log);

  check(ours.size() == 3, "both entries and the choice are decided and carried out");
  check(ours == theirs, "the greedy composition decides what the engine's greedy controller decides, in order");
  check(ours.front() != "Choice_Task",
    "the costless entries are not held behind the costly choice listed before them");

  std::cerr << "ALL PASSED (competition)\n";
  return 0;
}
