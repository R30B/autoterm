#include <gtest/gtest.h>
#include "autoterm/ipc.h"
#include <chrono>
#include <thread>

using namespace autoterm;

TEST(IpcTest, RequestSerialization) {
    IpcRequest req;
    req.action = "new_window";
    req.sessionName = "target-node";
    req.windowName = "server";
    req.newName = "api";
    req.command = "uname -a";
    req.sentinel = "osc133";
    req.mode = "quiescence";
    req.promptDetection = "quiescence";
    req.detached = true;
    req.isRegex = true;
    req.quietMs = 250;
    req.timeoutMs = 15000;

    std::string serialized = req.serialize();
    EXPECT_FALSE(serialized.empty());

    IpcRequest deserialized = IpcRequest::deserialize(serialized);
    EXPECT_EQ(deserialized.action, "new_window");
    EXPECT_EQ(deserialized.sessionName, "target-node");
    EXPECT_EQ(deserialized.windowName, "server");
    EXPECT_EQ(deserialized.newName, "api");
    EXPECT_EQ(deserialized.command, "uname -a");
    EXPECT_EQ(deserialized.sentinel, "osc133");
    EXPECT_EQ(deserialized.mode, "quiescence");
    EXPECT_EQ(deserialized.promptDetection, "quiescence");
    EXPECT_TRUE(deserialized.detached);
    EXPECT_TRUE(deserialized.isRegex);
    EXPECT_EQ(deserialized.quietMs, 250);
    EXPECT_EQ(deserialized.timeoutMs, 15000);
}

TEST(IpcTest, ResponseSerialization) {
    IpcResponse resp;
    resp.success = true;
    resp.exitCode = 0;
    resp.output = "Linux host 5.15.0-generic\n";

    WindowInfo w0;
    w0.name = "server";
    w0.pid = 1234;
    w0.status = "running";
    w0.active = true;
    w0.uptimeSec = 42;
    w0.promptDetection = "quiescence";
    w0.logFile = "sess1_server_24112026_153000.log";

    WindowInfo w1;
    w1.name = "client";
    w1.pid = 1235;
    w1.status = "running";
    w1.active = false;
    w1.uptimeSec = 12;
    w1.promptDetection = "sentinel";
    w1.logFile = "sess1_client_24112026_153030.log";

    SessionInfo s1;
    s1.name = "sess1";
    s1.pid = 1234;
    s1.status = "running";
    s1.uptimeSec = 42;
    s1.logFile = w0.logFile;
    s1.activeWindow = "server";
    s1.windows.push_back(w0);
    s1.windows.push_back(w1);
    resp.sessions.push_back(s1);
    resp.windows.push_back(w0);
    resp.windows.push_back(w1);

    std::string serialized = resp.serialize();
    EXPECT_FALSE(serialized.empty());

    IpcResponse deserialized = IpcResponse::deserialize(serialized);
    EXPECT_TRUE(deserialized.success);
    EXPECT_EQ(deserialized.exitCode, 0);
    EXPECT_EQ(deserialized.output, "Linux host 5.15.0-generic\n");
    ASSERT_EQ(deserialized.sessions.size(), 1u);
    EXPECT_EQ(deserialized.sessions[0].name, "sess1");
    EXPECT_EQ(deserialized.sessions[0].activeWindow, "server");
    EXPECT_EQ(deserialized.sessions[0].pid, 1234);
    EXPECT_EQ(deserialized.sessions[0].status, "running");
    EXPECT_EQ(deserialized.sessions[0].uptimeSec, 42u);
    EXPECT_EQ(deserialized.sessions[0].logFile, "sess1_server_24112026_153000.log");
    ASSERT_EQ(deserialized.sessions[0].windows.size(), 2u);
    EXPECT_EQ(deserialized.sessions[0].windows[0].name, "server");
    EXPECT_TRUE(deserialized.sessions[0].windows[0].active);
    EXPECT_EQ(deserialized.sessions[0].windows[1].name, "client");
    EXPECT_EQ(deserialized.sessions[0].windows[1].promptDetection, "sentinel");
    ASSERT_EQ(deserialized.windows.size(), 2u);
    EXPECT_EQ(deserialized.windows[1].logFile, w1.logFile);
}

TEST(IpcTest, DuplexClientServerCommunication) {
#ifdef _WIN32
    std::string testEndpoint = "\\\\.\\pipe\\autoterm_test_ipc_duplex";
#else
    std::string testEndpoint = "/tmp/autoterm_test_ipc_duplex.sock";
#endif

    IpcServer server;
    server.setHandler([](const IpcRequest& req) -> IpcResponse {
        IpcResponse resp;
        if (req.action == "echo") {
            resp.success = true;
            resp.output = "ECHO: " + req.command;
            resp.exitCode = 0;
        } else {
            resp.success = false;
            resp.errorMessage = "unknown action";
            resp.exitCode = 1;
        }
        return resp;
    });

    ASSERT_TRUE(server.start(testEndpoint));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    IpcClient client;
    ASSERT_TRUE(client.connect(testEndpoint, 3000));
    EXPECT_TRUE(client.isConnected());

    IpcRequest req;
    req.action = "echo";
    req.command = "Hello IPC!";

    IpcResponse resp;
    ASSERT_TRUE(client.sendRequest(req, resp, 3000));
    EXPECT_TRUE(resp.success);
    EXPECT_EQ(resp.output, "ECHO: Hello IPC!");
    EXPECT_EQ(resp.exitCode, 0);

    // Multiple requests on the same connection
    IpcRequest req2;
    req2.action = "echo";
    req2.command = "Second Message";
    IpcResponse resp2;
    ASSERT_TRUE(client.sendRequest(req2, resp2, 3000));
    EXPECT_TRUE(resp2.success);
    EXPECT_EQ(resp2.output, "ECHO: Second Message");

    client.disconnect();
    EXPECT_FALSE(client.isConnected());

    server.stop();
    EXPECT_FALSE(server.isRunning());
}

TEST(IpcTest, ServerCleanShutdownWithoutClients) {
#ifdef _WIN32
    std::string testEndpoint = "\\\\.\\pipe\\autoterm_test_ipc_shutdown";
#else
    std::string testEndpoint = "/tmp/autoterm_test_ipc_shutdown.sock";
#endif

    IpcServer server;
    ASSERT_TRUE(server.start(testEndpoint));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    server.stop();
    EXPECT_FALSE(server.isRunning());
}
