// Includes
#include <Windows.h>
#include <d3d11.h>
#include <MinHook.h>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#pragma comment(lib, "d3d11.lib")

// --- Offsets for CS2 build 1.42.0.1 (approximate, verify for your build)
constexpr uintptr_t GEntityList = 0x27145B0;               // Actor list address in memory
constexpr uintptr_t GLocalPlayerController = 0x2536300;   // Local player controller address
constexpr uintptr_t GViewMatrix = 0x25643D0;              // View matrix address

// Forward declarations
typedef HRESULT(__stdcall* PresentFn)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
PresentFn oPresent = nullptr;

ID3D11Device*           g_pd3dDevice = nullptr;
ID3D11DeviceContext*    g_pd3dDeviceContext = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

// Minimal FVector and Actor structs (replace with real ones during reversing)
struct FVector {
    float X, Y, Z;
};

struct USceneComponent {
    FVector RelativeLocation; // Position in world
};

struct AActor {
    USceneComponent* RootComponent;
    // Other fields may exist; check actual reversing
};

struct APlayerController {
    AActor* AcknowledgedPawn;
};

// Memory read (direct access since it's an internal DLL)
template<typename T>
inline T Read(uintptr_t address) {
    return *reinterpret_cast<T*>(address);
}

// Get actor list (example)
AActor** GetEntityList() {
    return reinterpret_cast<AActor**>(GEntityList);
}

// Get local player (example)
APlayerController* GetLocalPlayerController() {
    return reinterpret_cast<APlayerController*>(GLocalPlayerController);
}

// 4x4 view matrix (row major)
struct ViewMatrix_t {
    float m[4][4];
};

ViewMatrix_t& GetViewMatrix() {
    return *reinterpret_cast<ViewMatrix_t*>(GViewMatrix);
}

// World-to-screen projection
bool WorldToScreen(const FVector& pos, FVector& screen, const ViewMatrix_t& vm, int windowWidth, int windowHeight) {
    float clipX = pos.X * vm.m[0][0] + pos.Y * vm.m[0][1] + pos.Z * vm.m[0][2] + vm.m[0][3];
    float clipY = pos.X * vm.m[1][0] + pos.Y * vm.m[1][1] + pos.Z * vm.m[1][2] + vm.m[1][3];
    float clipW = pos.X * vm.m[3][0] + pos.Y * vm.m[3][1] + pos.Z * vm.m[3][2] + vm.m[3][3];

    if (clipW < 0.1f)
        return false;

    float NDCx = clipX / clipW;
    float NDCy = clipY / clipW;

    screen.X = (windowWidth / 2.0f) + (NDCx * windowWidth) / 2.0f;
    screen.Y = (windowHeight / 2.0f) - (NDCy * windowHeight) / 2.0f;

    return true;
}

// Create and clean up RenderTarget
void CreateRenderTarget(IDXGISwapChain* pSwapChain) {
    ID3D11Texture2D* pBackBuffer;
    pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

// Present hook
HRESULT __stdcall hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    static bool initialized = false;
    if (!initialized) {
        if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&g_pd3dDevice))) {
            g_pd3dDevice->GetImmediateContext(&g_pd3dDeviceContext);
            CreateRenderTarget(pSwapChain);

            ImGui::CreateContext();
            ImGui_ImplWin32_Init(GetForegroundWindow());  // Active window
            ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
            initialized = true;
        }
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // Read local player
    auto localPC = GetLocalPlayerController();
    if (localPC && localPC->AcknowledgedPawn) {
        // Iterate actors
        AActor** entities = GetEntityList();
        if (entities) {
            ImGui::Begin("CS2 Wallhack");
            ImGui::Text("Visible enemies:");

            RECT rect;
            GetClientRect(GetForegroundWindow(), &rect);
            int w = rect.right - rect.left;
            int h = rect.bottom - rect.top;
            auto vm = GetViewMatrix();

            for (int i = 0; i < 1024; ++i) {
                AActor* actor = entities[i];
                if (!actor || actor == localPC->AcknowledgedPawn) continue;

                FVector worldPos = actor->RootComponent->RelativeLocation;
                FVector screenPos;
                if (WorldToScreen(worldPos, screenPos, vm, w, h)) {
                    ImGui::Text("Enemy at %.0f, %.0f", screenPos.X, screenPos.Y);
                    ImGui::GetBackgroundDrawList()->AddRect(ImVec2(screenPos.X - 20, screenPos.Y - 40), ImVec2(screenPos.X + 20, screenPos.Y), IM_COL32(255, 0, 0, 255));
                }
            }
            ImGui::End();
        }
    }

    ImGui::Render();
    g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    return oPresent(pSwapChain, SyncInterval, Flags);
}

// Get Present from a temporary SwapChain
void* GetD3D11PresentAddr() {
    IDXGISwapChain* pSwapChain = nullptr;
    ID3D11Device* pDevice = nullptr;
    ID3D11DeviceContext* pContext = nullptr;

    DXGI_SWAP_CHAIN_DESC swapChainDesc = {};
    swapChainDesc.BufferCount = 1;
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferDesc.Width = 100;
    swapChainDesc.BufferDesc.Height = 100;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = GetForegroundWindow();
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.Windowed = TRUE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(NULL,
        D3D_DRIVER_TYPE_HARDWARE,
        NULL,
        0,
        NULL,
        0,
        D3D11_SDK_VERSION,
        &swapChainDesc,
        &pSwapChain,
        &pDevice,
        NULL,
        &pContext);

    if (FAILED(hr))
        return nullptr;

    void** vTable = *reinterpret_cast<void***>(pSwapChain);
    void* presentAddr = vTable[8]; // Present - 9th function

    pSwapChain->Release();
    pDevice->Release();
    pContext->Release();

    return presentAddr;
}

DWORD WINAPI MainThread(LPVOID) {
    if (MH_Initialize() != MH_OK)
        return 1;

    void* pPresent = GetD3D11PresentAddr();
    if (!pPresent)
        return 1;

    if (MH_CreateHook(pPresent, &hkPresent, reinterpret_cast<void**>(&oPresent)) != MH_OK)
        return 1;

    if (MH_EnableHook(pPresent) != MH_OK)
        return 1;

    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hModule, DWORD dwReason, LPVOID) {
    if (dwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
