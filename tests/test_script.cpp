#include <gtest/gtest.h>
#include "autoterm/script.h"
#include <fstream>
#include <sstream>

using namespace autoterm;

TEST(ScriptTest, Task5_1_ParseYamlStructure) {
    const std::string yaml = R"(
name: Test Script
timeout: 15s
vars:
  greeting: hello
steps:
  - spawn: cmd.exe /c echo hi
  - expect: hi
  - sendline: echo done
  - sleep: 100ms
  - log: Finished test
  - exit: 0
)";

    ScriptRunner runner;
    std::string err;
    ASSERT_TRUE(runner.loadString(yaml, &err)) << err;

    const auto& def = runner.getDefinition();
    EXPECT_EQ(def.name, "Test Script");
    EXPECT_EQ(def.defaultTimeoutMs, 15000u);
    EXPECT_EQ(def.vars.at("greeting"), "hello");
    ASSERT_EQ(def.steps.size(), 6u);
    EXPECT_EQ(def.steps[0].type, StepType::Spawn);
    EXPECT_EQ(def.steps[1].type, StepType::Expect);
    EXPECT_EQ(def.steps[2].type, StepType::SendLine);
    EXPECT_EQ(def.steps[3].type, StepType::Sleep);
    EXPECT_EQ(def.steps[4].type, StepType::Log);
    EXPECT_EQ(def.steps[5].type, StepType::Exit);
}

TEST(ScriptTest, Task5_2_VariableSubstitution) {
    const std::string yaml = R"(
name: Var Test
vars:
  host: example.com
  user: admin
steps:
  - log: Connect to ${user}@${host}
)";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    // Test default substitution
    std::string text = "${user}@${host}";
    EXPECT_TRUE(runner.substituteVars(text));
    EXPECT_EQ(text, "admin@example.com");

    // Test CLI override
    runner.setVar("host", "override.com");
    text = "${user}@${host}";
    EXPECT_TRUE(runner.substituteVars(text));
    EXPECT_EQ(text, "admin@override.com");

    // Test environment variable
#ifdef _WIN32
    _putenv("AUTOTERM_TEST_ENV=test_env_val");
#else
    setenv("AUTOTERM_TEST_ENV", "test_env_val", 1);
#endif
    text = "${env.AUTOTERM_TEST_ENV}";
    EXPECT_TRUE(runner.substituteVars(text));
    EXPECT_EQ(text, "test_env_val");

    // Test undefined variable error
    std::string err;
    text = "Connecting to ${undefined_variable_xyz}";
    EXPECT_FALSE(runner.substituteVars(text, &err));
    EXPECT_NE(err.find("undefined_variable_xyz"), std::string::npos);
}

#ifdef _WIN32
static const std::string kScriptShell = "cmd.exe";
static const std::string kScriptPrompt = ">";
#else
static const std::string kScriptShell = "sh -i";
static const std::string kScriptPrompt = "$";
#endif

TEST(ScriptTest, Task5_3_ExecuteSimpleScript) {
    const std::string yaml = "name: Exec Test\n"
                             "timeout: 5s\n"
                             "steps:\n"
                             "  - spawn: " + kScriptShell + "\n"
                             "  - expect: \"" + kScriptPrompt + "\"\n"
                             "  - sendline: echo hello\n"
                             "  - expect: hello\n"
                             "  - sendline: exit\n";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);
}

TEST(ScriptTest, Task5_4_VariableCaptureFromRegex) {
    const std::string yaml = "name: Capture Test\n"
                             "timeout: 5s\n"
                             "steps:\n"
                             "  - spawn: " + kScriptShell + "\n"
                             "  - expect: \"" + kScriptPrompt + "\"\n"
                             "  - sendline: echo package-3.14.159\n"
                             "  - expect: \"package-(\\\\d+\\\\.\\\\d+\\\\.\\\\d+)\"\n"
                             "    regex: true\n"
                             "    capture:\n"
                             "      var: ver\n"
                             "      group: 1\n"
                             "  - sendline: \"echo captured_is_${ver}\"\n"
                             "  - expect: \"captured_is_3.14.159\"\n"
                             "  - sendline: exit\n";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);
}

TEST(ScriptTest, Task5_5_ConditionalExecution) {
    const std::string yaml = R"(
name: If Test
timeout: 5s
vars:
  mode: debug
steps:
  - if: "${mode} == debug"
    then:
      - log: In debug mode
    else:
      - log: In release mode
)";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    std::stringstream logs;
    ExpectResult res = runner.run(&logs);
    EXPECT_EQ(res.error, AutoTermError::Success);
    EXPECT_NE(logs.str().find("In debug mode"), std::string::npos);
}

TEST(ScriptTest, Task5_6_RepeatLoop) {
    const std::string yaml = R"(
name: Repeat Test
steps:
  - repeat: 3
    steps:
      - log: IterationLoop
)";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    std::stringstream logs;
    ExpectResult res = runner.run(&logs);
    EXPECT_EQ(res.error, AutoTermError::Success);

    std::string s = logs.str();
    size_t count = 0;
    size_t pos = 0;
    while ((pos = s.find("IterationLoop", pos)) != std::string::npos) {
        ++count;
        pos += 13;
    }
    EXPECT_EQ(count, 3u);
}

TEST(ScriptTest, Task5_7_TimeoutOverride) {
    const std::string yaml = "name: Timeout Override Test\n"
                             "timeout: 1s\n"
                             "steps:\n"
                             "  - spawn: " + kScriptShell + "\n"
                             "  - expect: \"" + kScriptPrompt + "\"\n"
                             "    timeout: 5s\n"
                             "  - sendline: exit\n";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));
    const auto& def = runner.getDefinition();
    EXPECT_EQ(def.defaultTimeoutMs, 1000u);
    EXPECT_EQ(def.steps[1].timeoutMs, 5000u);

    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);
}

TEST(ScriptTest, Task5_8_OnErrorHandling) {
    const std::string yaml = "name: OnError Test\n"
                             "timeout: 1s\n"
                             "steps:\n"
                             "  - spawn: " + kScriptShell + "\n"
                             "  - expect: never_ever_found_pattern\n"
                             "    timeout: 500ms\n"
                             "    on_error:\n"
                             "      - log: TriggeredOnErrorBlock\n"
                             "      - sendline: exit\n";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));

    std::stringstream logs;
    ExpectResult res = runner.run(&logs);
    EXPECT_EQ(res.error, AutoTermError::Success);
    EXPECT_NE(logs.str().find("TriggeredOnErrorBlock"), std::string::npos);
}

TEST(ScriptTest, Task5_9_ParseErrors) {
    ScriptRunner runner;
    std::string err;

    // Non-existent file
    EXPECT_FALSE(runner.loadFile("non_existent_file_98765.yaml", &err));
    EXPECT_EQ(runner.getLastError(), AutoTermError::ScriptFileNotFound);
    EXPECT_NE(err.find("not found"), std::string::npos);

    // Invalid YAML syntax
    const std::string badYaml = "key: [unclosed sequence";
    EXPECT_FALSE(runner.loadString(badYaml, &err));
    EXPECT_EQ(runner.getLastError(), AutoTermError::ScriptParseError);
    EXPECT_NE(err.find("line"), std::string::npos);

    // Missing steps field
    const std::string missingSteps = "name: No Steps Script\ntimeout: 10s\n";
    EXPECT_FALSE(runner.loadString(missingSteps, &err));
    EXPECT_EQ(runner.getLastError(), AutoTermError::ScriptParseError);
    EXPECT_NE(err.find("steps"), std::string::npos);
}

TEST(ScriptTest, InteractStepParsingAndExecution) {
#ifdef _WIN32
    const std::string spawnLine = "  - spawn: cmd.exe /c exit 0\n";
#else
    const std::string spawnLine = "  - spawn: /bin/sh -c \"exit 0\"\n";
#endif
    const std::string yaml = "name: Interact Test\n"
                             "steps:\n" +
                             spawnLine +
                             "  - interact:\n"
                             "      escape: \"ctrl+]\"\n"
                             "      notice: \"Starting interaction\"\n"
                             "      detach: \"Detaching\"\n";

    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yaml));
    const auto& steps = runner.getDefinition().steps;
    ASSERT_EQ(steps.size(), 2u);
    EXPECT_EQ(steps[1].type, StepType::Interact);
    EXPECT_EQ(steps[1].interactOptions.escapeChar, 0x1D);
    EXPECT_EQ(steps[1].interactOptions.noticeMessage, "Starting interaction");
    EXPECT_EQ(steps[1].interactOptions.detachMessage, "Detaching");

    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);
}

TEST(ScriptTest, Task7_1_ParseExamples) {
    ScriptRunner runner;
    std::string err;

    auto findFile = [](const std::string& path) -> std::string {
        if (std::ifstream(path).good()) return path;
        if (std::ifstream("../" + path).good()) return "../" + path;
        return path;
    };

    EXPECT_TRUE(runner.loadFile(findFile("examples/ssh_login.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/ssh_hop.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/installer_automation.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/wsl_fedora.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/multihop_ssh.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/interactive_demo.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());

    EXPECT_TRUE(runner.loadFile(findFile("examples/multihop_ssh_interact.yaml"), &err)) << err;
    EXPECT_FALSE(runner.getDefinition().steps.empty());
}
