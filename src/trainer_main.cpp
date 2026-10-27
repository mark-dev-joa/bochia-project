// Boccia Trainer (design/trainer/DESIGN.md): the window, the command line and the hidden checks.
#include "trainer_app.hpp"
#include "build_info.hpp"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <windows.h>
#include <shellapi.h>
#include <chrono>
#include <iostream>
#include <map>

using namespace boccia::trainer;
namespace fs = std::filesystem;
namespace theme = boccia::labeler::theme;

namespace {
std::string utf8(const fs::path& path) { const auto text = path.u8string(); return {text.begin(), text.end()}; }
fs::path fromUtf8(const char* text) { const std::string value(text); return fs::path(std::u8string(value.begin(), value.end())); }
// boccia_trainer.exe --version prints the build time and git hash: into a pipe when there is one, else onto the console it was started from.
void sayVersion() {
    if (!GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) { FILE* out{}; freopen_s(&out, "CONOUT$", "w", stdout); }
    std::cout << boccia::versionString() << "\n" << std::flush;
}
fs::path localAppData() { wchar_t location[32768]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", location, 32768); return fs::path(location); }
}

int main() {
    int argc = 0; auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    Config config;
    bool hidden = false;
    std::string view, selfTest;
    fs::path capture, recent, fixture;
    std::vector<fs::path> addExports;
    int width = 1440, height = 850, timeoutSeconds = 30, selectRun = -1;
    try {
        for (int i = 1; i < argc; ++i) {
            const std::wstring argument = args[i];
            auto value = [&]() { if (i + 1 >= argc) throw std::runtime_error("옵션 값이 없습니다: " + utf8(argument)); return fs::path(args[++i]); };
            if (argument == L"--version") { sayVersion(); LocalFree(args); return 0; }
            else if (argument == L"--project") config.open = value();
            else if (argument == L"--smoke-hidden") hidden = true;
            else if (argument == L"--recent") recent = value();
            else if (argument == L"--view") view = utf8(value());
            else if (argument == L"--fake-jobs") config.fakeJobs = utf8(value());
            else if (argument == L"--add-export") addExports.push_back(value());
            else if (argument == L"--select-run") selectRun = std::stoi(value().wstring());
            else if (argument == L"--self-test") selfTest = utf8(value());
            else if (argument == L"--fixture") fixture = value();
            else if (argument == L"--capture") capture = value();
            else if (argument == L"--width") width = std::stoi(value().wstring());
            else if (argument == L"--height") height = std::stoi(value().wstring());
            else if (argument == L"--timeout") timeoutSeconds = std::stoi(value().wstring());
            else throw std::runtime_error("알 수 없는 옵션: " + utf8(argument));
        }
    } catch (const std::exception& error) { LocalFree(args); std::cerr << error.what() << "\n"; return 4; }
    LocalFree(args);
    // A hidden check reads the recent list it is given and writes none; the window reads and keeps the user's.
    config.rememberRecent = !hidden;
    config.recent = hidden ? recent : (recent.empty() ? localAppData() / "Boccia" / "trainer-projects.json" : recent);
    if ((view == "run" || view == "result") && config.fakeJobs.empty()) config.fakeJobs = view == "run" ? "running" : "result";
    config.gpu = boccia::hub::gpu();
    config.hidden = hidden;
    // A check on the fixture works on a copy of its project, so the fixture stays as the captures need it. The exports are
    // named by absolute paths, so only the project folder is copied.
    fs::path copies;
    if (!fixture.empty()) {
        copies = fs::temp_directory_path() / ("boccia-trainer-ui-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto project = fixture / fs::path(u8"공 검출 2026-10");
        try { fs::create_directories(copies); fs::copy(project, copies / project.filename(), fs::copy_options::recursive); }
        catch (const std::exception& error) { std::cerr << error.what() << "\n"; return 4; }
        config.open = copies / project.filename();
    }

    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3); glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (hidden) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    auto window = glfwCreateWindow(width, height, "Boccia Trainer", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 2; }
    glfwSetWindowSizeLimits(window, 1280, 720, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window); glfwSwapInterval(1);
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) { glfwDestroyWindow(window); glfwTerminate(); return 3; }
    IMGUI_CHECKVERSION(); ImGui::CreateContext(); ImGui::GetIO().IniFilename = nullptr;
    theme::loadFonts(); theme::apply();
    ImGui_ImplGlfw_InitForOpenGL(window, true); ImGui_ImplOpenGL3_Init("#version 330");
    int result = 0;
    try {
        App app(std::move(config));
        glfwSetWindowUserPointer(window, &app);
        glfwSetDropCallback(window, [](GLFWwindow* target, int count, const char** files) {
            std::vector<fs::path> paths;
            for (int i = 0; i < count; ++i) paths.push_back(fromUtf8(files[i]));
            static_cast<App*>(glfwGetWindowUserPointer(target))->dropped(std::move(paths));
        });
        if (!addExports.empty()) app.dropped(addExports);
        if (!view.empty()) app.showForCapture(view);
        if (selectRun >= 0) app.selectRunForCapture(selectRun);
        const auto start = std::chrono::steady_clock::now();
        int settled = 0, step = 0;
        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            app.tick();
            if (hidden && !selfTest.empty() && app.idle() && !app.selfCheckStep(selfTest, step++)) {
                static const std::map<std::string, const char*> passed{
                    {"start", "PASS: new training project made and opened from the start screen"},
                    {"data", "PASS: data tab assigns, proposes, adds hub collects once and drops a missing export"},
                    {"train", "PASS: train tab saves choices, starts a fake queue and stops it"},
                    {"close", "PASS: closing during a run asks, keeps working or stops and closes"}};
                std::cout << passed.at(selfTest) << std::endl;
                selfTest.clear();
                glfwSetWindowShouldClose(window, true);
            }
            // Closing while a run goes asks first (the app's 학습 중 dialog); once stopped there, the window closes.
            if (glfwWindowShouldClose(window) && !app.canClose() && !app.closeApproved()) { glfwSetWindowShouldClose(window, false); app.askClose(); }
            if (app.closeApproved() && selfTest.empty()) glfwSetWindowShouldClose(window, true);
            ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
            app.draw();
            ImGui::Render();
            int framebufferWidth, framebufferHeight; glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
            glViewport(0, 0, framebufferWidth, framebufferHeight); glClearColor(.051f, .059f, .071f, 1); glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            // A capture: the screen settled for six frames, read back and written as PNG.
            if (hidden && selfTest.empty() && !view.empty() && app.idle() && ++settled >= 6) {
                if (!capture.empty()) {
                    if (capture.has_parent_path()) fs::create_directories(capture.parent_path());
                    cv::Mat pixels(framebufferHeight, framebufferWidth, CV_8UC3);
                    glPixelStorei(GL_PACK_ALIGNMENT, 1);
                    glReadPixels(0, 0, framebufferWidth, framebufferHeight, GL_BGR, GL_UNSIGNED_BYTE, pixels.data);
                    cv::flip(pixels, pixels, 0);
                    if (!cv::imwrite(utf8(capture), pixels)) throw std::runtime_error("캡처를 저장하지 못했습니다: " + utf8(capture));
                }
                if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL 오류");
                std::cout << "PASS: trainer " << view << " rendered without GL errors" << std::endl;
                glfwSetWindowShouldClose(window, true);
            }
            // A capture fails on any error shown; a self-test checks the errors it expects itself.
            if (hidden && ((selfTest.empty() && !app.error().empty()) || std::chrono::steady_clock::now() - start > std::chrono::seconds(timeoutSeconds)))
                throw std::runtime_error(app.error().empty() ? "시간 초과" : app.error());
            glfwSwapBuffers(window);
        }
    } catch (const std::exception& error) { std::cerr << error.what() << "\n"; result = 4; }
    ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext(); glfwDestroyWindow(window); glfwTerminate();
    if (!copies.empty()) { std::error_code ignored; fs::remove_all(copies, ignored); }
    return result;
}
