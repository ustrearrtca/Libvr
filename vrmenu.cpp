// vrmenu.cpp - Plugin natif Unity (Android arm64, OpenGL ES 3) : menu ImGui
// Le menu est dessine par ImGui dans une texture GL (FBO) sur le thread de rendu de Unity.
// C# affiche cette texture sur un quad et envoie la position du laser + la gachette.
// Projet Unity : Graphics API = OpenGLES3 uniquement (pas Vulkan).

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <GLES3/gl3.h>
#include <sys/system_properties.h>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#define EXPORT extern "C" __attribute__((visibility("default")))
typedef void (*UnityRenderingEvent)(int eventId);

static const int TEX_W = 1024, TEX_H = 640;

struct Item {
    int type;            // 0 toggle, 1 bouton, 2 slider
    int tab;
    std::string label;
    bool  b = false;
    float f = 0, mn = 0, mx = 1;
    int   clicks = 0;
};

static std::mutex g_lock;
static std::vector<std::string> g_tabs;
static std::vector<Item> g_items;
static int   g_selectedTab = 0;

static GLuint g_fbo = 0, g_tex = 0;
static bool   g_init = false;
static float  g_mouseX = -1, g_mouseY = -1, g_scroll = 0;
static int    g_mouseDown = 0, g_prevDown = 0;
static std::chrono::steady_clock::time_point g_last;

// 0 inconnu, 2 = Quest 2, 3 = Quest 3, 4 = Quest 3S
static int DetectHeadset() {
    char model[PROP_VALUE_MAX] = {0};
    __system_property_get("ro.product.model", model);
    std::string m(model);
    if (m.find("3S") != std::string::npos) return 4;
    if (m.find("Quest 3") != std::string::npos) return 3;
    if (m.find("Quest 2") != std::string::npos) return 2;
    return 0;
}
static const char* HeadsetName(int h) {
    return h == 4 ? "Quest 3S" : h == 3 ? "Quest 3" : h == 2 ? "Quest 2" : "VR";
}

static int TabIndex(const char* name) {
    for (int i = 0; i < (int)g_tabs.size(); ++i) if (g_tabs[i] == name) return i;
    g_tabs.push_back(name);
    return (int)g_tabs.size() - 1;
}

// ---------------------------------------------------------------- Rendu
static void ApplyStyle(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowRounding = 0; s.FrameRounding = 10; s.GrabRounding = 10; s.ChildRounding = 12;
    s.FramePadding = {14 * scale, 10 * scale}; s.ItemSpacing = {12 * scale, 12 * scale};
    s.WindowPadding = {20 * scale, 20 * scale};
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]       = {0.07f, 0.07f, 0.11f, 1.f};
    c[ImGuiCol_ChildBg]        = {0.10f, 0.10f, 0.16f, 1.f};
    c[ImGuiCol_FrameBg]        = {0.14f, 0.14f, 0.22f, 1.f};
    c[ImGuiCol_FrameBgHovered] = {0.20f, 0.20f, 0.32f, 1.f};
    c[ImGuiCol_Button]         = {0.18f, 0.38f, 0.95f, 0.85f};
    c[ImGuiCol_ButtonHovered]  = {0.28f, 0.48f, 1.00f, 1.f};
    c[ImGuiCol_ButtonActive]   = {0.12f, 0.30f, 0.80f, 1.f};
    c[ImGuiCol_CheckMark]      = {0.35f, 0.95f, 0.55f, 1.f};
    c[ImGuiCol_SliderGrab]     = {0.35f, 0.60f, 1.00f, 1.f};
    c[ImGuiCol_Header]         = {0.18f, 0.38f, 0.95f, 0.40f};
}

static void DrawUI(ImVec2 cursor) {
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({(float)TEX_W, (float)TEX_H});
    ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored({0.4f, 0.7f, 1.f, 1.f}, "MENU");
    ImGui::SameLine(); ImGui::TextDisabled("%s", HeadsetName(DetectHeadset()));
    ImGui::Separator();

    ImGui::BeginChild("tabs", {TEX_W * 0.22f, 0}, true);
    for (int i = 0; i < (int)g_tabs.size(); ++i)
        if (ImGui::Selectable(g_tabs[i].c_str(), g_selectedTab == i, 0, {0, 56})) g_selectedTab = i;
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("content", {0, 0}, true);
    for (int i = 0; i < (int)g_items.size(); ++i) {
        Item& it = g_items[i];
        if (it.tab != g_selectedTab) continue;
        ImGui::PushID(i);
        if (it.type == 0)      ImGui::Checkbox(it.label.c_str(), &it.b);
        else if (it.type == 1) { if (ImGui::Button(it.label.c_str(), {-1, 0})) it.clicks++; }
        else                   ImGui::SliderFloat(it.label.c_str(), &it.f, it.mn, it.mx);
        ImGui::PopID();
    }
    ImGui::EndChild();

    if (cursor.x >= 0)
        ImGui::GetForegroundDrawList()->AddCircleFilled(cursor, 7.f, IM_COL32(255, 255, 255, 230));
    ImGui::End();
}

static void Init() {
    if (g_init) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {(float)TEX_W, (float)TEX_H};
    float scale = (DetectHeadset() == 2) ? 1.15f : 1.0f;
    io.FontGlobalScale = 1.6f * scale;
    ApplyStyle(scale);
    ImGui_ImplOpenGL3_Init("#version 300 es");

    glGenTextures(1, &g_tex);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TEX_W, TEX_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &g_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_tex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    g_last = std::chrono::steady_clock::now();
    g_init = true;
}

static void Frame() {
    if (!g_init) return;
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - g_last).count();
    g_last = now;
    if (dt < 0.001f) dt = 0.001f; if (dt > 0.1f) dt = 0.1f;

    float mx, my, sc; int down;
    { std::lock_guard<std::mutex> l(g_lock); mx = g_mouseX; my = g_mouseY; sc = g_scroll; g_scroll = 0; down = g_mouseDown; }

    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = dt;
    bool hit = mx >= 0;
    io.AddMousePosEvent(hit ? mx : -FLT_MAX, hit ? my : -FLT_MAX);
    if (down != g_prevDown) { io.AddMouseButtonEvent(0, hit && down); g_prevDown = down; }
    if (hit && std::fabs(sc) > 0.0001f) io.AddMouseWheelEvent(0, sc);

    GLint prevFbo, vp[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glViewport(0, 0, TEX_W, TEX_H);
    glClearColor(0.07f, 0.07f, 0.11f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    { std::lock_guard<std::mutex> l(g_lock); DrawUI(hit ? ImVec2(mx, my) : ImVec2(-1, -1)); }
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
}

static void Shutdown() {
    if (!g_init) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    glDeleteFramebuffers(1, &g_fbo);
    glDeleteTextures(1, &g_tex);
    g_fbo = g_tex = 0; g_init = false;
}

// Appele par Unity sur le thread de rendu (GL.IssuePluginEvent)
static void OnRenderEvent(int id) {
    if (id == 1) Init();
    else if (id == 2) Frame();
    else if (id == 3) Shutdown();
}

// ---------------------------------------------------------------- API exportee
EXPORT UnityRenderingEvent VRMenu_GetRenderEventFunc() { return OnRenderEvent; }
EXPORT intptr_t VRMenu_GetTexture() { return (intptr_t)g_tex; }
EXPORT int VRMenu_GetHeadset() { return DetectHeadset(); }

EXPORT int VRMenu_AddToggle(const char* tab, const char* label, int start) {
    std::lock_guard<std::mutex> l(g_lock);
    Item it; it.type = 0; it.tab = TabIndex(tab); it.label = label; it.b = start != 0;
    g_items.push_back(it); return (int)g_items.size() - 1;
}
EXPORT int VRMenu_AddButton(const char* tab, const char* label) {
    std::lock_guard<std::mutex> l(g_lock);
    Item it; it.type = 1; it.tab = TabIndex(tab); it.label = label;
    g_items.push_back(it); return (int)g_items.size() - 1;
}
EXPORT int VRMenu_AddSlider(const char* tab, const char* label, float mn, float mx, float start) {
    std::lock_guard<std::mutex> l(g_lock);
    Item it; it.type = 2; it.tab = TabIndex(tab); it.label = label; it.mn = mn; it.mx = mx; it.f = start;
    g_items.push_back(it); return (int)g_items.size() - 1;
}
EXPORT int VRMenu_GetToggle(int id) {
    std::lock_guard<std::mutex> l(g_lock);
    return (id >= 0 && id < (int)g_items.size() && g_items[id].b) ? 1 : 0;
}
EXPORT float VRMenu_GetSlider(int id) {
    std::lock_guard<std::mutex> l(g_lock);
    return (id >= 0 && id < (int)g_items.size()) ? g_items[id].f : 0.f;
}
EXPORT int VRMenu_PollButton(int id) {   // renvoie le nombre de clics depuis le dernier appel
    std::lock_guard<std::mutex> l(g_lock);
    if (id < 0 || id >= (int)g_items.size()) return 0;
    int c = g_items[id].clicks; g_items[id].clicks = 0; return c;
}
// x,y en pixels de texture (0..1024, 0..640, origine en haut a gauche), x < 0 = pas de pointeur
EXPORT void VRMenu_SetInput(float x, float y, int down, float scroll) {
    std::lock_guard<std::mutex> l(g_lock);
    g_mouseX = x; g_mouseY = y; g_mouseDown = down; g_scroll += scroll;
}
