// Chaos Live Editor 진입점: GLFW 3.3 창, Dear ImGui OpenGL3 초기화 및 메인 루프
#include "LiveClient.h"
#include "Panels.h"

#include <GLFW/glfw3.h>

#include "imgui.h"
#if __has_include("imgui_impl_glfw.h")
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#else
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace
{
struct AppState
{
    float timeScale{1.0f};
    int lastSyncedSeq{-1};
    double lastTimeScaleEdit{-10.0};
};

AppState gState;

void glfwErrorCallback(int error, const char* description)
{
    std::fprintf(stderr, "GLFW Error %d: %s\n", error, description ? description : "");
}

std::string fontPath(const char* fileName)
{
    const char* winDir = std::getenv("WINDIR");
    std::string dir = (winDir && *winDir) ? winDir : "C:/Windows";
    return dir + "/Fonts/" + fileName;
}

// Korean UI font. With the dynamic font atlas (ImGui 1.92+, OpenGL3 backend) glyphs are rasterized on demand,
// so no glyph range list is passed: every Hangul syllable, jamo and symbol in the font is available.
// Segoe UI Symbol is merged as a fallback for symbols Malgun Gothic lacks (arrows, check marks, shapes).
void loadFonts(ImGuiIO& io)
{
    std::error_code ec;
    ImFont* font = nullptr;
    for (const char* name : {"malgun.ttf", "gulim.ttc"})
    {
        const std::string path = fontPath(name);
        if (std::filesystem::exists(path, ec) && !ec)
            font = io.Fonts->AddFontFromFileTTF(path.c_str(), 16.0f, nullptr, nullptr);
        if (font)
            break;
    }
    if (!font)
    {
        io.Fonts->AddFontDefault();
        return;
    }
    const std::string symbolPath = fontPath("seguisym.ttf");
    if (std::filesystem::exists(symbolPath, ec) && !ec)
    {
        ImFontConfig merge;
        merge.MergeMode = true;
        io.Fonts->AddFontFromFileTTF(symbolPath.c_str(), 16.0f, &merge, nullptr);
    }
}

void sendSimpleOp(LiveClient& client, const char* op)
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = op;
    client.sendCommand(std::move(cmd));
}

void drawTopMenuBar(LiveClient& client, double now)
{
    if (!ImGui::BeginMainMenuBar())
        return;

    const bool connected = client.isConnected(now);
    const ImVec4 statusCol = connected ? ImVec4(0.28f, 0.88f, 0.42f, 1.0f) : ImVec4(0.88f, 0.42f, 0.36f, 1.0f);
    ImGui::TextColored(statusCol, connected ? "Connected" : "Disconnected");

    if (client.hasTelemetry())
    {
        const double age = client.lastTelemetryAge(now);
        ImGui::TextDisabled("(%.1fs)", age);
    }

    ImGui::Separator();
    const std::string gameName = client.hasTelemetry() ? client.telemetry().str("game", "Unknown") : "-";
    ImGui::Text("게임: %s", gameName.c_str());

    ImGui::Separator();
    drawRecompileMenuItem(client);

    ImGui::Separator();
    if (ImGui::SmallButton("일시정지"))
        sendSimpleOp(client, "pause");
    if (ImGui::SmallButton("재개"))
        sendSimpleOp(client, "resume");
    if (ImGui::SmallButton("스텝"))
        sendSimpleOp(client, "step");

    // 텔레메트리의 time_scale을 동기화하되, 방금 조작한 직후에는 되돌아가지 않게 보호한다.
    if (client.hasTelemetry() && client.telemetrySeq() != gState.lastSyncedSeq)
    {
        gState.lastSyncedSeq = client.telemetrySeq();
        if ((now - gState.lastTimeScaleEdit) > 0.6)
        {
            if (const auto* frame = client.telemetry().find("frame"); frame && frame->isObject())
                gState.timeScale = static_cast<float>(frame->num("time_scale", gState.timeScale));
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("시간 배율");
    ImGui::SetNextItemWidth(140.0f);
    if (ImGui::SliderFloat("##time_scale", &gState.timeScale, 0.05f, 4.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp))
    {
        gState.lastTimeScaleEdit = now;
        game::json::Value cmd = game::json::Value::object();
        cmd["op"] = "set_time_scale";
        cmd["value"] = static_cast<double>(gState.timeScale);
        client.sendCommand(std::move(cmd));
    }
    if (ImGui::SmallButton("1.0x"))
    {
        gState.timeScale = 1.0f;
        gState.lastTimeScaleEdit = now;
        game::json::Value cmd = game::json::Value::object();
        cmd["op"] = "set_time_scale";
        cmd["value"] = 1.0;
        client.sendCommand(std::move(cmd));
    }

    if (client.hasTelemetry())
    {
        if (const auto* logArr = client.telemetry().find("log"); logArr && logArr->isArray() && !logArr->arr.empty())
        {
            const auto& last = logArr->arr.back();
            if (last.isString() && !last.s.empty())
            {
                ImGui::Separator();
                ImGui::TextDisabled("로그: %s", last.s.c_str());
            }
        }
    }

    ImGui::EndMainMenuBar();
}
} // namespace

int main()
{
    glfwSetErrorCallback(glfwErrorCallback);
    if (!glfwInit())
        return 1;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(1440, 900, "Chaos Live Editor", nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;

    loadFonts(io);

    if (!ImGui_ImplGlfw_InitForOpenGL(window, true))
    {
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330"))
    {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    LiveClient client;

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        const double now = glfwGetTime();
        client.poll(now);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        drawTopMenuBar(client, now);

        drawPerfPanel(client);
        drawRenderDebugPanel(client);
        drawParamsPanel(client);
        drawCurvesPanel(client);
        drawEntitiesPanel(client);
        drawBtPanel(client);
        drawMapPanel(client);
        drawBuildPanel(client);

        ImGui::Render();

        int displayW = 0;
        int displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.08f, 0.10f, 0.13f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    shutdownBuildPanel();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
