/*
 * main.cpp  —  Bekon Executor
 * ImGui + DirectX 11  |  Login  |  Script/Hub/Console/Settings
 */

#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <TlHelp32.h>
#include <commdlg.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <winhttp.h>
#include <shellapi.h>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_win32.h"
#include "imgui/imgui_impl_dx11.h"

#include "Auth.h"
#include "Injector.h"
#include "PipeClient.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")

// ─── Constants ────────────────────────────────────────────────────────────────
static constexpr int   WIN_W  = 880;
static constexpr int   WIN_H  = 600;
static constexpr char  VER[]  = "1.0";
static constexpr int   LEVEL  = 7;
static constexpr wchar_t DLL_NAME[] = L"heart.dll";
static constexpr wchar_t ROBLOX[]   = L"RobloxPlayerBeta.exe";

// ─── DirectX globals ──────────────────────────────────────────────────────────
static ID3D11Device*            g_Device    = nullptr;
static ID3D11DeviceContext*     g_Ctx       = nullptr;
static IDXGISwapChain*          g_Swap      = nullptr;
static ID3D11RenderTargetView*  g_RTV       = nullptr;
static HWND                     g_hWnd      = nullptr;

// ─── State ────────────────────────────────────────────────────────────────────
static bool g_Running       = true;
static bool g_LoggedIn      = false;

// Login
static char g_User[128]     = {};
static char g_Pass[128]     = {};
static bool g_SaveCreds     = false;
static char g_LoginErr[128] = {};

// Script editor — 5 tabs
static const size_t SCRIPT_BUF_SIZE = 4 * 1024 * 1024;
static const int    MAX_TABS        = 5;
static char*        g_ScriptBuf     = nullptr;   // current active tab (ptr into g_Tabs)
static char*        g_Tabs[MAX_TABS]= {};
static char         g_TabNames[MAX_TABS][32] = {"Script 1","Script 2","Script 3","Script 4","Script 5"};
static int          g_ActiveTab     = 0;

// Console
static std::mutex   g_ConMtx;
static std::string  g_ConText;

// Injection state
static std::atomic<bool>  g_Injected    { false };
static std::atomic<bool>  g_Injecting   { false };
static std::atomic<DWORD> g_RobloxPID   { 0 };

// ── Roblox version info ───────────────────────────────────────────────────────
static std::string g_RobloxLocalVersion  = "Unknown";
static std::string g_RobloxLatestVersion = "Checking...";
static std::string g_VersionStatus       = "...";

// Script history
static std::vector<std::string> g_History;
static constexpr const char* HIST_FILE = "history.txt";

// Settings
static bool g_AutoInject  = false;
static bool g_AlwaysOnTop = true;
static time_t g_LastFailTime = 0;

// ─── Script Hub ───────────────────────────────────────────────────────────────
struct HubEntry { const char* name; const char* desc; const char* script; };
static const HubEntry g_Hub[] = {
    { "Infinite Yield",
      "Full admin commands for any game",
      R"(loadstring(game:HttpGet("https://raw.githubusercontent.com/EdgeIY/infinite-yield/master/source"))())" },
    { "Dex Explorer",
      "Full Roblox instance viewer",
      R"(loadstring(game:HttpGet("https://raw.githubusercontent.com/LorekeeperZinnia/Dex/master/source.lua"))())" },
    { "Dark Dex v3",
      "Dark-themed instance explorer",
      R"(loadstring(game:HttpGet("https://raw.githubusercontent.com/iPilot/DarkDex-v3/main/source.lua"))())" },
    { "Universal ESP",
      "Boxes + names over all players",
      R"(local Plr=game:GetService("Players")
local RS=game:GetService("RunService")
local Cam=workspace.CurrentCamera
local me=Plr.LocalPlayer
local function makeESP(p)
    if p==me then return end
    local box=Drawing.new("Square")
    box.Thickness=2;box.Color=Color3.fromRGB(255,50,50);box.Filled=false;box.Visible=false
    local lbl=Drawing.new("Text")
    lbl.Size=14;lbl.Color=Color3.fromRGB(255,255,255);lbl.Outline=true;lbl.Visible=false
    RS.RenderStepped:Connect(function()
        local c=p.Character
        if not c then box.Visible=false;lbl.Visible=false;return end
        local r=c:FindFirstChild("HumanoidRootPart")
        if not r then box.Visible=false;lbl.Visible=false;return end
        local pos,on=Cam:WorldToViewportPoint(r.Position)
        if not on then box.Visible=false;lbl.Visible=false;return end
        local sc=1/pos.Z*100
        box.Size=Vector2.new(sc*1.5,sc*2.5);box.Position=Vector2.new(pos.X-sc*.75,pos.Y-sc*1.25);box.Visible=true
        lbl.Text=p.Name;lbl.Position=Vector2.new(pos.X,pos.Y-sc*1.4);lbl.Visible=true
    end)
end
for _,p in ipairs(Plr:GetPlayers())do makeESP(p)end
Plr.PlayerAdded:Connect(makeESP))" },
    { "Speed Hack",
      "Set WalkSpeed to 100 (default=16)",
      R"(game:GetService("Players").LocalPlayer.Character.Humanoid.WalkSpeed=100)" },
    { "Fly Script",
      "Toggle fly with F key",
      R"(local UIS=game:GetService("UserInputService")
local RS=game:GetService("RunService")
local p=game:GetService("Players").LocalPlayer
local fly,bv,bg=false
local function toggle()
    fly=not fly
    local c=p.Character if not c then return end
    local r=c:FindFirstChild("HumanoidRootPart") if not r then return end
    if fly then
        bv=Instance.new("BodyVelocity",r);bv.MaxForce=Vector3.new(1e5,1e5,1e5)
        bg=Instance.new("BodyGyro",r);bg.MaxTorque=Vector3.new(1e5,1e5,1e5);bg.P=1e4
    else if bv then bv:Destroy()end if bg then bg:Destroy()end end
end
UIS.InputBegan:Connect(function(i,g)if g then return end if i.KeyCode==Enum.KeyCode.F then toggle()end end)
RS.Heartbeat:Connect(function()
    if not fly then return end
    local cam=workspace.CurrentCamera
    local v=Vector3.new()
    if UIS:IsKeyDown(Enum.KeyCode.W)then v=v+cam.CFrame.LookVector end
    if UIS:IsKeyDown(Enum.KeyCode.S)then v=v-cam.CFrame.LookVector end
    if UIS:IsKeyDown(Enum.KeyCode.A)then v=v-cam.CFrame.RightVector end
    if UIS:IsKeyDown(Enum.KeyCode.D)then v=v+cam.CFrame.RightVector end
    if UIS:IsKeyDown(Enum.KeyCode.Space)then v=v+Vector3.new(0,1,0)end
    if UIS:IsKeyDown(Enum.KeyCode.LeftShift)then v=v-Vector3.new(0,1,0)end
    bv.Velocity=v*60;bg.CFrame=cam.CFrame
end)print("Fly: press F to toggle"))" },
    { "No Clip",
      "Walk through walls",
      R"(local nc=true
game:GetService("RunService").Stepped:Connect(function()
    if not nc then return end
    for _,p in ipairs(game:GetService("Players").LocalPlayer.Character:GetDescendants())do
        if p:IsA("BasePart")then p.CanCollide=false end
    end
end))" },
    { "Anti-AFK",
      "Prevents idle kick",
      R"(local VPS=game:GetService("VirtualInputManager");local t=0
game:GetService("RunService").Heartbeat:Connect(function(dt)
    t=t+dt if t>=60 then t=0
    VPS:SendKeyEvent(true,Enum.KeyCode.W,false,game)
    task.wait(0.05)VPS:SendKeyEvent(false,Enum.KeyCode.W,false,game)end
end)print("Anti-AFK active"))" },
    { "Kill All",
      "Sets all players HP to 0",
      R"(for _,p in ipairs(game:GetService("Players"):GetPlayers())do
    if p~=game:GetService("Players").LocalPlayer then
        local c=p.Character if c then
            local h=c:FindFirstChildOfClass("Humanoid")
            if h then h.Health=0 end
        end
    end
end)" },
    { "RemoteSpy Lite",
      "Prints all FireServer calls",
      R"(local mt=getrawmetatable(game);local oi=mt.__index;setreadonly(mt,false)
mt.__index=newcclosure(function(s,k)
    local v=oi(s,k)
    if(s:IsA("RemoteEvent")or s:IsA("RemoteFunction"))and k=="FireServer"then
        return newcclosure(function(_,...)print("[RemoteSpy] "..s:GetFullName(),...)return v(s,...)end)
    end return v
end);setreadonly(mt,true);print("RemoteSpy active"))" },
};
static constexpr size_t HUB_COUNT = sizeof(g_Hub) / sizeof(g_Hub[0]);

// ─── Helpers ──────────────────────────────────────────────────────────────────

static std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path().wstring();
}

static void Log(const std::string& msg) {
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[32];
    sprintf_s(ts, "[%02d:%02d:%02d]  ", st.wHour, st.wMinute, st.wSecond);
    std::lock_guard<std::mutex> lk(g_ConMtx);
    g_ConText += ts;
    g_ConText += msg;
    g_ConText += "\n";
    if (g_ConText.size() > 64 * 1024) // cap at 64KB
        g_ConText = g_ConText.substr(g_ConText.size() - 32 * 1024);
}

static void PushHistory(const std::string& script) {
    if (script.empty()) return;
    if (!g_History.empty() && g_History.back() == script) return;
    g_History.push_back(script);
    if (g_History.size() > 20) g_History.erase(g_History.begin());
    std::ofstream f(HIST_FILE, std::ios::trunc);
    for (auto& s : g_History) {
        std::string line = s;
        for (auto& c : line) if (c == '\n') c = '\x01';
        f << line << "\n";
    }
}

static void LoadHistory() {
    std::ifstream f(HIST_FILE);
    std::string line;
    while (std::getline(f, line)) {
        for (auto& c : line) if (c == '\x01') c = '\n';
        g_History.push_back(line);
    }
}

// ─── Injection thread ─────────────────────────────────────────────────────────
static void DoInject() {
    if (g_Injecting.exchange(true)) return;
    struct Guard { ~Guard() { g_Injecting = false; } } guard;
    try {

    auto dllPath = std::filesystem::path(GetExeDir()) / DLL_NAME;
    Log("Injecting " + dllPath.filename().string() + "...");

    if (!std::filesystem::exists(dllPath)) {
        Log("[!] heart.dll not found next to BekonExecutor.exe");
        return;
    }

    // ManualMap — maps PE sections directly, no LoadLibraryW, no module list entry
    auto result = Injector::ManualMap(
        dllPath.wstring(),
        ROBLOX,
        [](const std::string& m){ Log("  " + m); }
    );

    if (result != Injector::Result::OK) {
        g_LastFailTime = time(nullptr);
        Log("[!] Inject FAILED: " + std::string(Injector::ResultStr(result)));
        if (result == Injector::Result::ERR_PROCESS_NOT_FOUND)
            Log("    Join a game in Roblox first, then inject.");
        else if (result == Injector::Result::ERR_OPEN_PROCESS)
            Log("    Run BekonExecutor.exe as Administrator.");
        else if (result == Injector::Result::ERR_THREAD || result == Injector::Result::ERR_TIMEOUT)
            Log("    Byfron blocked the thread — rejoin game and retry.");
        return;
    }

    g_Injected = true;
    Log("[+] === Injection successful! ===");
    Log("[*] Waiting for heart.dll to initialize...");

    // Poll pipe — heart.dll InitThread has Sleep(3500) before API resolves
    // Give 8s upfront then poll 40x500ms = 28s total max
    Sleep(8000);
    for (int i = 0; i < 40; ++i) {
        if (PipeClient::IsReady()) {
            Log("[+] heart.dll pipe LIVE — API active!");
            Sleep(300);
            PipeClient::Send("print('bekon executor on top ez')");
            Log("[+] Roblox console: 'bekon executor on top ez'");
            return;
        }
        if (i == 10) Log("[*] Still waiting for pipe... (normal, up to 20s)");
        Sleep(500);
    }
    Log("[!] Pipe timeout — DLL may not have initialized.");
    Log("    Try: rejoin game and inject again.");

    } catch (const std::exception& e) {
        Log("Inject exception: " + std::string(e.what()));
    } catch (...) {
        Log("Inject: unknown exception caught");
    }
}

// ─── Process monitor thread ───────────────────────────────────────────────────
static void MonitorThread() {
    while (g_Running) {
        DWORD pid = Injector::GetPID(ROBLOX);
        g_RobloxPID = pid;
        if (!pid && g_Injected) {
            g_Injected = false;
            Log("Roblox closed — injection reset.");
        }
        Sleep(2000);
    }
}

// ─── F8 hotkey thread ─────────────────────────────────────────────────────────
static void HotkeyThread() {
    while (g_Running) {
        if (GetAsyncKeyState(VK_F8) & 0x8001) {
            // Execute script
            std::string script(g_ScriptBuf);
            if (!script.empty()) {
                if (!g_Injected) { Log("Not injected yet."); }
                else {
                    bool ok = PipeClient::Send(script);
                    if (ok) { Log("Script executed via F8 (" + std::to_string(script.size()) + " chars)"); PushHistory(script); }
                    else     { Log("Pipe send failed — wait ~3s after inject."); }
                }
            }
            Sleep(600);
        }
        Sleep(50);
    }
}

// ─── DirectX ─────────────────────────────────────────────────────────────────
static bool CreateDX(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.Flags  = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow= hWnd;
    sd.SampleDesc  = {1,0};
    sd.Windowed    = TRUE;
    sd.SwapEffect  = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    D3D_FEATURE_LEVEL lvls[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    return SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,
        lvls,2,D3D11_SDK_VERSION,&sd,&g_Swap,&g_Device,&fl,&g_Ctx));
}
static void CreateRTV() {
    ID3D11Texture2D* bb;
    g_Swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_Device->CreateRenderTargetView(bb, nullptr, &g_RTV);
    bb->Release();
}
static void CleanupDX() {
    if (g_RTV)  g_RTV->Release();
    if (g_Swap) g_Swap->Release();
    if (g_Ctx)  g_Ctx->Release();
    if (g_Device)g_Device->Release();
}

// ─── ImGui Theme ──────────────────────────────────────────────────────────────
static void ApplyTheme() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 6; s.FrameRounding = 4; s.GrabRounding = 4;
    s.TabRounding = 4; s.PopupRounding = 4; s.ChildRounding = 4;
    s.FramePadding = {8,5}; s.ItemSpacing = {8,6};
    s.ScrollbarSize = 12; s.WindowBorderSize = 1;
    auto* c = s.Colors;
    c[ImGuiCol_WindowBg]         = {0.06f,0.06f,0.06f,1.f};
    c[ImGuiCol_ChildBg]          = {0.08f,0.08f,0.08f,1.f};
    c[ImGuiCol_PopupBg]          = {0.07f,0.07f,0.07f,1.f};
    c[ImGuiCol_Border]           = {0.16f,0.16f,0.16f,1.f};
    c[ImGuiCol_FrameBg]          = {0.11f,0.11f,0.11f,1.f};
    c[ImGuiCol_FrameBgHovered]   = {0.15f,0.15f,0.15f,1.f};
    c[ImGuiCol_FrameBgActive]    = {0.19f,0.19f,0.19f,1.f};
    c[ImGuiCol_TitleBg]          = {0.04f,0.04f,0.04f,1.f};
    c[ImGuiCol_TitleBgActive]    = {0.07f,0.07f,0.07f,1.f};
    c[ImGuiCol_Button]           = {0.13f,0.13f,0.13f,1.f};
    c[ImGuiCol_ButtonHovered]    = {0.20f,0.20f,0.20f,1.f};
    c[ImGuiCol_ButtonActive]     = {0.09f,0.09f,0.09f,1.f};
    c[ImGuiCol_Header]           = {0.13f,0.13f,0.13f,1.f};
    c[ImGuiCol_HeaderHovered]    = {0.20f,0.20f,0.20f,1.f};
    c[ImGuiCol_Tab]              = {0.08f,0.08f,0.08f,1.f};
    c[ImGuiCol_TabHovered]       = {0.18f,0.18f,0.18f,1.f};
    c[ImGuiCol_TabActive]        = {0.15f,0.15f,0.15f,1.f};
    c[ImGuiCol_ScrollbarBg]      = {0.05f,0.05f,0.05f,1.f};
    c[ImGuiCol_ScrollbarGrab]    = {0.22f,0.22f,0.22f,1.f};
    c[ImGuiCol_CheckMark]        = {0.80f,0.18f,0.18f,1.f};
    c[ImGuiCol_SliderGrab]       = {0.75f,0.16f,0.16f,1.f};
    c[ImGuiCol_Text]             = {0.90f,0.90f,0.90f,1.f};
    c[ImGuiCol_TextDisabled]     = {0.42f,0.42f,0.42f,1.f};
    c[ImGuiCol_Separator]        = {0.16f,0.16f,0.16f,1.f};
}

// ─── File dialog helpers ──────────────────────────────────────────────────────
static std::string OpenFileDlg() {
    char path[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize= sizeof(ofn); ofn.hwndOwner = g_hWnd;
    ofn.lpstrFile  = path; ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter= "Lua Scripts\0*.lua;*.txt\0All Files\0*.*\0";
    ofn.Flags      = OFN_FILEMUSTEXIST;
    if (GetOpenFileNameA(&ofn)) return path;
    return {};
}
static std::string SaveFileDlg() {
    char path[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize= sizeof(ofn); ofn.hwndOwner = g_hWnd;
    ofn.lpstrFile  = path; ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter= "Lua Script\0*.lua\0Text File\0*.txt\0";
    ofn.lpstrDefExt= "lua"; ofn.Flags = OFN_OVERWRITEPROMPT;
    if (GetSaveFileNameA(&ofn)) return path;
    return {};
}

// ─── Push-red style helper ───────────────────────────────────────────────────
static void PushRedStyle() {
    ImGui::PushStyleColor(ImGuiCol_Button,       {0.60f,0.10f,0.10f,1.f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,{0.78f,0.16f,0.16f,1.f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, {0.45f,0.07f,0.07f,1.f});
}
static void PopRedStyle() { ImGui::PopStyleColor(3); }

// ─── UI: Login ────────────────────────────────────────────────────────────────
static void RenderLogin() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({io.DisplaySize.x*.5f, io.DisplaySize.y*.5f},
                            ImGuiCond_Always, {.5f,.5f});
    ImGui::SetNextWindowSize({360,0}, ImGuiCond_Always);
    ImGui::Begin("##login", nullptr,
        ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|
        ImGuiWindowFlags_NoMove   |ImGuiWindowFlags_NoScrollbar);

    ImGui::SetCursorPosX((360 - ImGui::CalcTextSize("REX EXECUTOR").x) * .5f);
    ImGui::TextColored({0.85f,0.18f,0.18f,1.f}, "REX EXECUTOR");
    ImGui::SetCursorPosX((360 - ImGui::CalcTextSize("Level 7").x) * .5f);
    ImGui::TextDisabled("Level 7  |  v1.0");
    ImGui::Separator(); ImGui::Spacing();

    ImGui::Text("Username");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##u", g_User, sizeof(g_User));

    ImGui::Text("Password");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##p", g_Pass, sizeof(g_Pass), ImGuiInputTextFlags_Password);
    ImGui::Spacing();

    ImGui::Checkbox("Save for later", &g_SaveCreds);
    ImGui::Spacing();

    if (g_LoginErr[0])
        ImGui::TextColored({0.9f,0.2f,0.2f,1.f}, "%s", g_LoginErr);
    ImGui::Spacing();

    PushRedStyle();
    bool doLogin = ImGui::Button("Login", {-1, 32});
    PopRedStyle();
    doLogin |= ImGui::IsKeyPressed(ImGuiKey_Enter, false);

    if (doLogin) {
        if (Auth::Validate(g_User, g_Pass)) {
            if (g_SaveCreds) Auth::Save(g_User, g_Pass);
            else Auth::Clear();
            g_LoggedIn = true;
            g_LoginErr[0] = 0;
            Log("Logged in as  " + std::string(g_User));
        } else {
            strcpy_s(g_LoginErr, "Invalid username or password.");
        }
    }
    ImGui::End();
}

// ─── UI: Main Executor ────────────────────────────────────────────────────────
static int  g_HistSel = 0;
static bool g_ShowDllMissing = false;

static void RenderExecutor() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0,0}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::Begin("##ex", nullptr,
        ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|
        ImGuiWindowFlags_NoMove   |ImGuiWindowFlags_NoScrollbar|
        ImGuiWindowFlags_NoCollapse);

    // ── Status bar ─────────────────────────────────────────────────────────
    DWORD pid = g_RobloxPID.load();
    if (pid) {
        ImGui::TextColored({0.2f,0.8f,0.2f,1.f},"● Roblox PID %u", pid);
    } else {
        ImGui::TextColored({0.7f,0.2f,0.2f,1.f},"● Roblox not found");
    }
    ImGui::SameLine(0,24);
    if (g_Injecting) {
        ImGui::TextColored({0.85f,0.70f,0.10f,1.f},"Injecting...");
    } else if (g_Injected) {
        ImGui::TextColored({0.2f,0.8f,0.2f,1.f},"Injected [OK]");
    } else {
        ImGui::TextColored({0.7f,0.2f,0.2f,1.f},"Not injected");
    }
    ImGui::SameLine(0,24);
    ImGui::TextDisabled("F8 = Execute");
    ImGui::SameLine(0,30);
    // Version display top-right
    std::string verStr = "Roblox: " + g_RobloxLocalVersion;
    ImGui::TextDisabled("%s", verStr.c_str());
    ImGui::SameLine(0,12);
    if (g_VersionStatus == "Fetched") {
        ImGui::TextColored({0.2f,0.8f,0.2f,1.f}, "UP TO DATE");
    } else if (g_VersionStatus == "API Error") {
        ImGui::TextColored({0.7f,0.7f,0.2f,1.f}, "OFFLINE");
    } else {
        ImGui::TextDisabled("...");
    }
    ImGui::Separator(); ImGui::Spacing();

    // ── Tabs ───────────────────────────────────────────────────────────────
    if (ImGui::BeginTabBar("##tabs")) {

        // ── Script tab ─────────────────────────────────────────────────────
        if (ImGui::BeginTabItem("  Script  ")) {
            // Script sub-tabs
            if (ImGui::BeginTabBar("##stabs")) {
                for (int ti = 0; ti < MAX_TABS; ++ti) {
                    bool tabOpen = true;
                    if (ImGui::BeginTabItem(g_TabNames[ti], &tabOpen)) {
                        g_ActiveTab = ti;
                        g_ScriptBuf = g_Tabs[ti];
                        ImGui::EndTabItem();
                    }
                }
                ImGui::EndTabBar();
            }
            float editorH = io.DisplaySize.y - 235.f;
            ImGui::InputTextMultiline("##sc", g_ScriptBuf, SCRIPT_BUF_SIZE,
                {-1, editorH}, ImGuiInputTextFlags_AllowTabInput);
            ImGui::Spacing();

            // Row 1
            PushRedStyle();
            if (ImGui::Button("  Execute (F8)  ", {0,30})) {
                std::string sc(g_ScriptBuf);
                if (!sc.empty() && g_Injected) {
                    bool ok = PipeClient::Send(sc);
                    if (ok) { Log("Executed (" + std::to_string(sc.size()) + " chars)"); PushHistory(sc); }
                    else      Log("Pipe not ready — wait after inject.");
                } else if (!g_Injected) Log("Not injected yet.");
                else Log("No script to execute.");
            }
            PopRedStyle();
            ImGui::SameLine(0,4);
            if (ImGui::Button("  Inject DLL  ", {0,30}) && !g_Injecting) {
                auto dll = std::filesystem::path(GetExeDir()) / DLL_NAME;
                if (!std::filesystem::exists(dll)) {
                    g_ShowDllMissing = true;
                } else {
                    std::thread(DoInject).detach();
                }
            }
            ImGui::SameLine(0,4);
            if (ImGui::Button("  Clear  ", {0,30})) g_ScriptBuf[0] = 0;
            ImGui::SameLine(0,4);
            if (ImGui::Button("  Open  ", {0,30})) {
                auto p = OpenFileDlg();
                if (!p.empty()) {
                    std::ifstream f(p); std::stringstream ss; ss << f.rdbuf();
                    auto content = ss.str();
                    strncpy_s(g_ScriptBuf, SCRIPT_BUF_SIZE, content.c_str(), content.size());
                }
            }
            ImGui::SameLine(0,4);
            if (ImGui::Button("  Save  ", {0,30})) {
                auto p = SaveFileDlg();
                if (!p.empty()) {
                    std::ofstream f(p); f.write(g_ScriptBuf, strlen(g_ScriptBuf));
                }
            }

            ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
            ImGui::TextDisabled("Script History (last 20 — click to load)");
            ImGui::Spacing();

            if (!g_History.empty()) {
                std::vector<const char*> items;
                for (auto& h : g_History) items.push_back(h.c_str());
                // Show reversed (latest first)
                std::vector<std::string> labels;
                for (int i=(int)g_History.size()-1;i>=0;--i) {
                    auto& s = g_History[i];
                    std::string lbl = s.substr(0, std::min((size_t)80, s.size()));
                    for (auto& c : lbl) if (c=='\n') c=' ';
                    labels.push_back(lbl);
                }
                std::vector<const char*> ptrs;
                for (auto& l : labels) ptrs.push_back(l.c_str());
                ImGui::SetNextItemWidth(-1);
                ImGui::ListBox("##hist", &g_HistSel, ptrs.data(), (int)ptrs.size(), 4);
                if (ImGui::Button("Load Selected")) {
                    int idx = (int)g_History.size()-1 - g_HistSel;
                    if (idx >= 0 && idx < (int)g_History.size()) {
                        strncpy_s(g_ScriptBuf, SCRIPT_BUF_SIZE,
                            g_History[idx].c_str(), g_History[idx].size());
                    }
                }
                ImGui::SameLine(0,8);
                if (ImGui::Button("Clear History")) { g_History.clear(); DeleteFileA(HIST_FILE); }
            }

            ImGui::EndTabItem();
        }

        // ── Hub tab ────────────────────────────────────────────────────────
        if (ImGui::BeginTabItem("  Hub  ")) {
            ImGui::TextDisabled("Click a script to load it into the editor");
            ImGui::Spacing();
            ImGui::BeginChild("##hub", {-1,-1}, false);
            for (size_t i = 0; i < HUB_COUNT; ++i) {
                ImGui::TextColored({0.85f,0.25f,0.25f,1.f}, "%s", g_Hub[i].name);
                ImGui::SameLine(0,10);
                ImGui::TextDisabled("%s", g_Hub[i].desc);
                char lbl[64]; sprintf_s(lbl, "  Load '%s'  ##%zu", g_Hub[i].name, i);
                if (ImGui::Button(lbl)) {
                    strncpy_s(g_ScriptBuf, SCRIPT_BUF_SIZE,
                        g_Hub[i].script, strlen(g_Hub[i].script));
                    Log(std::string("Loaded from hub: ") + g_Hub[i].name);
                }
                ImGui::Separator(); ImGui::Spacing();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ── Console tab ───────────────────────────────────────────────────
        if (ImGui::BeginTabItem("  Console  ")) {
            ImGui::Spacing();
            {
                std::lock_guard<std::mutex> lk(g_ConMtx);
                ImGui::InputTextMultiline("##con",
                    const_cast<char*>(g_ConText.c_str()),
                    g_ConText.size() + 1,
                    {-1, io.DisplaySize.y - 140.f},
                    ImGuiInputTextFlags_ReadOnly);
            }
            if (ImGui::Button("Clear Console")) {
                std::lock_guard<std::mutex> lk(g_ConMtx);
                g_ConText.clear();
            }
            ImGui::EndTabItem();
        }

        // ── Settings tab ──────────────────────────────────────────────────
        if (ImGui::BeginTabItem("  Settings  ")) {
            ImGui::Spacing();
            ImGui::Text("Injection"); ImGui::Separator(); ImGui::Spacing();
            ImGui::Checkbox("Auto-inject when Roblox is detected", &g_AutoInject);
            ImGui::Spacing();
            ImGui::Text("Window"); ImGui::Separator(); ImGui::Spacing();
            if (ImGui::Checkbox("Always on top", &g_AlwaysOnTop)) {
                SetWindowPos(g_hWnd,
                    g_AlwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                    0,0,0,0, SWP_NOMOVE|SWP_NOSIZE);
            }
            ImGui::Spacing();
            ImGui::Text("Session"); ImGui::Separator(); ImGui::Spacing();
            if (ImGui::Button("Logout", {130,28})) {
                g_LoggedIn = false;
                g_User[0] = g_Pass[0] = 0;
                g_LoginErr[0] = 0;
            }
            ImGui::SameLine(0,8);
            if (ImGui::Button("Clear Saved Login", {160,28})) {
                Auth::Clear(); Log("Saved login cleared.");
            }
            ImGui::Spacing();
            ImGui::Text("About"); ImGui::Separator(); ImGui::Spacing();
            ImGui::TextDisabled("Bekon Executor  v1.0  |  Level 7");
            ImGui::TextDisabled("Injector: Manual Map  |  No thread hijack");
            ImGui::TextDisabled("Bypass: Byfron/Hyperion (kernel bypass needed for full bypass)");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    // ── DLL missing popup ─────────────────────────────────────────────────
    if (g_ShowDllMissing) {
        ImGui::OpenPopup("DLL Missing");
        g_ShowDllMissing = false;
    }
    ImGui::SetNextWindowSize({460,0}, ImGuiCond_Always);
    if (ImGui::BeginPopupModal("DLL Missing", nullptr,
        ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove)) {
        ImGui::TextColored({0.9f,0.2f,0.2f,1.f}, "heart.dll not found!");
        ImGui::Separator(); ImGui::Spacing();
        ImGui::TextWrapped("Place heart.dll next to BekonExecutor.exe\n"
            "Compile it from payload\\src\\dllmain.cpp:\n\n"
            "  VS2022: Open BekonExecutor.sln  →  Build All\n"
            "  build.bat: auto-compiles both exe and dll");
        ImGui::Spacing();
        if (ImGui::Button("  Got it  ", {-1,28})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::End();
}


// ── Roblox version checker ────────────────────────────────────────────────────
static std::string GetRobloxLocalVersion() {
    DWORD pid = g_RobloxPID.load();
    if (!pid) return "Not running";
    wchar_t exePath[MAX_PATH] = {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return "Unknown";
    DWORD sz = MAX_PATH;
    QueryFullProcessImageNameW(hProc, 0, exePath, &sz);
    CloseHandle(hProc);
    DWORD dummy;
    DWORD infoSz = GetFileVersionInfoSizeW(exePath, &dummy);
    if (!infoSz) return "Unknown";
    std::vector<BYTE> buf(infoSz);
    if (!GetFileVersionInfoW(exePath, 0, infoSz, buf.data())) return "Unknown";
    VS_FIXEDFILEINFO* ffi = nullptr; UINT ffiLen = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (LPVOID*)&ffi, &ffiLen)) return "Unknown";
    char ver[64];
    sprintf_s(ver, "%d.%d.%d.%d",
        HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
        HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
    return ver;
}

static std::string FetchLatestRobloxVersion() {
    HINTERNET hSess = WinHttpOpen(L"BekonExecutor/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSess) return "Error";
    HINTERNET hConn = WinHttpConnect(hSess, L"clientsettingscdn.roblox.com", 443, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return "Error"; }
    HINTERNET hReq  = WinHttpOpenRequest(hConn, L"GET",
        L"/v2/client-version/WindowsPlayer", nullptr, nullptr, nullptr,
        WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return "Error"; }
    DWORD sf = SECURITY_FLAG_IGNORE_UNKNOWN_CA|SECURITY_FLAG_IGNORE_CERT_CN_INVALID|
               SECURITY_FLAG_IGNORE_CERT_DATE_INVALID|SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(hReq, WINHTTP_OPTION_SECURITY_FLAGS, &sf, sizeof(sf));
    if (!WinHttpSendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(hReq, nullptr)) {
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
        return "Error";
    }
    std::string resp;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        std::string chunk(avail, '\0');
        DWORD read = 0;
        WinHttpReadData(hReq, &chunk[0], avail, &read);
        resp += chunk.substr(0, read);
    }
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    // Parse "clientVersionUpload" from JSON: {"version":"version-...","clientVersionUpload":"..."}
    auto pos = resp.find("\"version\":\"");
    if (pos == std::string::npos) return "Error";
    pos += 11;
    auto end = resp.find("\"", pos);
    return end != std::string::npos ? resp.substr(pos, end-pos) : "Error";
}

static void VersionCheckerThread() {
    while (g_Running) {
        DWORD pid = g_RobloxPID.load();
        if (pid) {
            g_RobloxLocalVersion = GetRobloxLocalVersion();
            if (g_RobloxLatestVersion == "Checking...")
                g_RobloxLatestVersion = FetchLatestRobloxVersion();
            if (g_RobloxLocalVersion != "Unknown" && g_RobloxLocalVersion != "Not running") {
                // Latest version string from Roblox API is like "version-abc123"
                // Local version is like "0.651.X.Y" — just show both
                g_VersionStatus = g_RobloxLatestVersion == "Error" ? "API Error" : "Fetched";
            } else {
                g_VersionStatus = "...";
            }
        } else {
            g_RobloxLocalVersion  = "Not running";
            g_VersionStatus       = "...";
        }
        Sleep(10000); // check every 10s
    }
}

// ─── WndProc ──────────────────────────────────────────────────────────────────
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);
static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    if (msg == WM_SIZE && g_Device && wParam != SIZE_MINIMIZED) {
        if (g_RTV) { g_RTV->Release(); g_RTV = nullptr; }
        g_Swap->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
        CreateRTV();
        return 0;
    }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ─── WinMain ─────────────────────────────────────────────────────────────────
INT WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    // Allocate script buffers for all tabs
    for (int i = 0; i < MAX_TABS; ++i) {
        g_Tabs[i] = new char[SCRIPT_BUF_SIZE]();
    }
    g_ScriptBuf = g_Tabs[0];

    LoadHistory();

    // Auto-login
    if (Auth::HasSaved()) {
        auto c = Auth::Load();
        if (Auth::Validate(c.user, c.pass)) {
            strncpy_s(g_User, c.user.c_str(), sizeof(g_User)-1);
            strncpy_s(g_Pass, c.pass.c_str(), sizeof(g_Pass)-1);
            g_SaveCreds = true;
            g_LoggedIn  = true;
        }
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC; wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst; wc.lpszClassName = L"BekonExec";
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    g_hWnd = CreateWindowExW(
        g_AlwaysOnTop ? WS_EX_TOPMOST : 0,
        wc.lpszClassName, L"Bekon Executor",
        WS_OVERLAPPEDWINDOW, 100, 100, WIN_W, WIN_H,
        nullptr, nullptr, hInst, nullptr);

    if (!CreateDX(g_hWnd)) { CleanupDX(); UnregisterClassW(wc.lpszClassName, hInst); return 1; }
    CreateRTV();
    ShowWindow(g_hWnd, SW_SHOW);
    UpdateWindow(g_hWnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ApplyTheme();
    ImGui_ImplWin32_Init(g_hWnd);
    ImGui_ImplDX11_Init(g_Device, g_Ctx);

    // Background threads
    std::thread(MonitorThread).detach();
    std::thread(HotkeyThread).detach();
    std::thread(VersionCheckerThread).detach();

    Log("Bekon Executor ready.");
    if (g_LoggedIn) Log("Logged in as  " + std::string(g_User));

    const float CC[4] = {0.04f,0.04f,0.04f,1.f};
    MSG msg{};
    while (g_Running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) g_Running = false;
        }
        if (!g_Running) break;
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (!g_LoggedIn) RenderLogin();
        else             RenderExecutor();

        ImGui::Render();
        g_Ctx->OMSetRenderTargets(1, &g_RTV, nullptr);
        g_Ctx->ClearRenderTargetView(g_RTV, CC);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_Swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDX();
    delete[] g_ScriptBuf;
    DestroyWindow(g_hWnd);
    UnregisterClassW(wc.lpszClassName, hInst);
    return 0;
}
