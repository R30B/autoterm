#include <gtest/gtest.h>
#include "autoterm/expect.h"
#include "autoterm/ansi.h"
#include <chrono>

using namespace autoterm;

#ifdef _WIN32
static const std::string kShell = "cmd.exe";
static const std::string kPrompt = ">";
#else
static const std::string kShell = "sh -i";
static const std::string kPrompt = "$";
#endif

// ─── Task Group 3: Pattern Matching Engine ──────────────────────────────────

TEST(ExpectTest, Task3_1_LiteralMatch) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    // Wait for initial prompt
    MatchResult prompt = engine.expect(kPrompt, 5000);
    ASSERT_TRUE(prompt.matched);

    engine.sendLine("echo hello_world");
    MatchResult res = engine.expect("hello_world", 5000);
    EXPECT_TRUE(res.matched);
    EXPECT_EQ(res.error, AutoTermError::Success);
    EXPECT_EQ(res.matchedText, "hello_world");

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task3_2_RegexMatchAndCaptures) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    engine.sendLine("echo version 1.2.3");
    MatchResult res = engine.expect(std::regex("version (\\d+\\.\\d+\\.\\d+)"), 5000);
    EXPECT_TRUE(res.matched);
    EXPECT_EQ(res.error, AutoTermError::Success);
    ASSERT_FALSE(res.captures.empty());
    EXPECT_EQ(res.captures[0], "1.2.3");

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task3_3_MultiPatternMatch) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    engine.sendLine("echo operation success");
    std::vector<std::string> patterns = {"error", "success", "timeout"};
    MatchResult res = engine.expect(patterns, 5000);
    EXPECT_TRUE(res.matched);
    EXPECT_EQ(res.matchIndex, 1);
    EXPECT_EQ(res.matchedText, "success");

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task3_4_TimeoutBehavior) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    auto start = std::chrono::steady_clock::now();
    MatchResult res = engine.expect("non_existent_pattern_xyz_999", 1000);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();

    EXPECT_FALSE(res.matched);
    EXPECT_EQ(res.error, AutoTermError::Timeout);
    EXPECT_GE(elapsed, 950);
    EXPECT_LT(elapsed, 2500);

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task3_5_BufferCarryForward) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    // Send compound command that outputs two lines
#ifdef _WIN32
    engine.sendLine("echo line_one & echo line_two");
#else
    engine.sendLine("echo line_one; echo line_two");
#endif

    MatchResult res1 = engine.expect("line_one", 5000);
    EXPECT_TRUE(res1.matched);

    // Second expect should match line_two immediately from buffer
    MatchResult res2 = engine.expect("line_two", 5000);
    EXPECT_TRUE(res2.matched);

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task3_6_AnsiStripping) {
    std::string rawWithAnsi = "\x1b[32mSuccess\x1b[0m";
    std::string stripped = stripAnsi(rawWithAnsi);
    EXPECT_EQ(stripped, "Success");

    // Test with OSC title sequence as well
    std::string titleAndColor = "\x1b]0;MyTitle\x07\x1b[1;31mErrorOccurred\x1b[0m";
    EXPECT_EQ(stripAnsi(titleAndColor), "ErrorOccurred");

    // Test ConPTY CSI H row jump and CSI C cursor-forward normalization
    std::string conpty = "\x1b[11;1HlineA\x1b[14;1HlineB\x1b[2Cend";
    EXPECT_EQ(stripAnsi(conpty), "\nlineA\nlineB  end");
}

TEST(ExpectTest, Task3_7_EofDetection) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c echo done");
#else
    ConPtySession session("/bin/sh", "-c \"echo done\"");
#endif
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    MatchResult res = engine.expect("never_matches", 5000);
    EXPECT_FALSE(res.matched);
    EXPECT_EQ(res.error, AutoTermError::Eof);
    EXPECT_NE(res.beforeMatch.find("done"), std::string::npos);
}

// ─── Task Group 4: Session Interaction ──────────────────────────────────────

TEST(ExpectTest, Task4_1_SendRawAndSendLine) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    // Send raw text
    EXPECT_TRUE(engine.send("echo raw_"));
    EXPECT_TRUE(engine.send("test"));
    EXPECT_TRUE(engine.sendLine(""));

    MatchResult res = engine.expect("raw_test", 5000);
    EXPECT_TRUE(res.matched);

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task4_2_SendControlAndSpecialKeys) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    // Type something but interrupt with Ctrl+C
    engine.send("echo should_be_interrupted");
    ASSERT_TRUE(engine.expect("should_be_interrupted", 2000).matched);
    EXPECT_TRUE(engine.sendControl('c'));

    // We should see a fresh prompt after Ctrl+C
    MatchResult res = engine.expect(kPrompt, 5000);
    EXPECT_TRUE(res.matched);

    // Test special key Enter
    EXPECT_TRUE(engine.sendSpecialKey(SpecialKey::Enter));
    EXPECT_TRUE(engine.expect(kPrompt, 5000).matched);

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task4_3_InteractChaining) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    std::vector<InteractStep> steps = {
        {kPrompt, "echo chained_step_1", false, 5000},
        {"chained_step_1", "echo chained_step_2", false, 5000},
        {"chained_step_2", "exit", false, 5000}
    };

    ExpectResult result = engine.interact(steps);
    EXPECT_EQ(result.error, AutoTermError::Success);
    EXPECT_EQ(result.exitCode, 0);

    session.waitForExit(2000);
}

TEST(ExpectTest, InteractivePassthroughOptions) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c exit 0");
#else
    ConPtySession session("/bin/sh", "-c \"exit 0\"");
#endif
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    InteractOptions options;
    options.escapeChar = 0x1D;
    options.noticeMessage = "";
    options.detachMessage = "";

    ExpectResult result = engine.interact(options);
    EXPECT_EQ(result.error, AutoTermError::Success);
}

TEST(ExpectTest, WaitForQuiescenceSettling) {
#ifdef _WIN32
    ConPtySession session("cmd.exe");
#else
    ConPtySession session("/bin/sh");
#endif
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    // Initial prompt settling
    MatchResult r1 = engine.waitForQuiescence(150, 5000);
    EXPECT_TRUE(r1.matched);
    EXPECT_EQ(r1.error, AutoTermError::Success);

    // Send a command and wait for output settling
    engine.sendLine("echo QUIESCENCE_SETTLED");
    MatchResult r2 = engine.waitForQuiescence(150, 5000);
    EXPECT_TRUE(r2.matched);
    EXPECT_EQ(r2.error, AutoTermError::Success);
    EXPECT_NE(r2.beforeMatch.find("QUIESCENCE_SETTLED"), std::string::npos);

    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, DetachSequenceDetection) {
    // 1. Raw ASCII control characters
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1d", 0x1D));   // Ctrl+]
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x05", 0x1D));   // Ctrl+E fallback
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1c", 0x1D));   // Ctrl+\ fallback
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x11", 0x1D));   // Ctrl+Q fallback
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x03", 0x03));   // Configured Ctrl+C

    // 2. Windows VT input / CSI u sequences
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[93;5u", 0x1D));   // Ctrl+] (code 93)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[101;5u", 0x1D));  // Ctrl+E (code 101)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[69;5u", 0x1D));   // Ctrl+E uppercase (code 69)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[92;5u", 0x1D));   // Ctrl+\ (code 92)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[113;5u", 0x1D));  // Ctrl+Q (code 113)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[99;5u", 0x03));   // Configured Ctrl+C (code 99 = 'c')

    // 3. win32-input-mode sequences (Windows Terminal, psmux, ConPTY)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[221;27;29;1;8;1_", 0x1D));  // Ctrl+] (Vk=221, Uc=29)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[69;18;5;1;8;1_", 0x1D));    // Ctrl+E (Vk=69, Uc=5)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[220;26;28;1;8;1_", 0x1D));  // Ctrl+\ (Vk=220, Uc=28)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[81;16;17;1;8;1_", 0x1D));   // Ctrl+Q (Vk=81, Uc=17)
    EXPECT_TRUE(ExpectEngine::isDetachSequence("\x1b[67;46;3;1;8;1_", 0x03));    // Configured Ctrl+C (Uc=3)

    // 4. Negative cases - regular text and keys should NOT detach
    EXPECT_FALSE(ExpectEngine::isDetachSequence("ls -la\n", 0x1D));
    EXPECT_FALSE(ExpectEngine::isDetachSequence("e", 0x1D));
    EXPECT_FALSE(ExpectEngine::isDetachSequence("]", 0x1D));
    EXPECT_FALSE(ExpectEngine::isDetachSequence("\x1b[A", 0x1D));      // Up arrow
    EXPECT_FALSE(ExpectEngine::isDetachSequence("\x1b[B", 0x1D));      // Down arrow
    EXPECT_FALSE(ExpectEngine::isDetachSequence("\x1b[3~", 0x1D));     // Delete
    EXPECT_FALSE(ExpectEngine::isDetachSequence("\x1b[69;18;101;1;0;1_", 0x1D)); // Normal key 'e' without Ctrl (Uc=101, no Ctrl)
    EXPECT_FALSE(ExpectEngine::isDetachSequence("", 0x1D));
}

TEST(ExpectTest, Task4_4_InterCharacterDelay) {
    ConPtySession session(kShell);
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    ASSERT_TRUE(engine.expect(kPrompt, 5000).matched);

    engine.setSendDelay(50);
    EXPECT_EQ(engine.getSendDelay(), 50u);

    auto start = std::chrono::steady_clock::now();
    engine.send("abc");
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();

    EXPECT_GE(elapsed, 90);

    engine.setSendDelay(0);
    engine.sendLine("");
    engine.expect(kPrompt, 5000);
    engine.sendLine("exit");
    session.waitForExit(2000);
}

TEST(ExpectTest, Task4_5_ReadAll) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c echo immediate_drain");
#else
    ConPtySession session("/bin/sh", "-c \"echo immediate_drain\"");
#endif
    ASSERT_TRUE(session.isValid());
    ExpectEngine engine(session);

    session.waitForExit(3000);
    std::string all = engine.readAll();
    EXPECT_NE(all.find("immediate_drain"), std::string::npos);
    EXPECT_TRUE(engine.getBuffer().empty());
}
