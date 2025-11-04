
#ifndef HOOKS_H
#define HOOKS_H

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <exception>
#include <mutex>
#include <thread>
#include <chrono>
#include <atomic>
#include <future>
#include <vector>
#include <queue>
#include <condition_variable>
#include <functional>

#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_android.h"
#include "imgui/fonts/GoogleSans.h"
#include "font.h"
#include "Unity/Vector3.hpp"
#include "Unity/Vector2.hpp"
#include "Unity/Rect.h"
#include "Unity/Quaternion.h"
#include "Unity/Color.h"

#include "ByNameModding/Tools.h"
#include "ByNameModding/fake_dlfcn.h"
#include "ByNameModding/Il2Cpp.h"

#include "Utils.h"
#include "bools.h"
#include "Drawing.h"
#include "Dobby/dobby.h"

#define libName "libil2cpp.so"

#define HOOK(ret, func, ...) \
    ret (*orig##func)(__VA_ARGS__); \
    ret my##func(__VA_ARGS__)

std::mutex drawMutex; 
std::atomic<bool> g_RestartDrawing(false); 

// 线程池类
class ThreadPool {
public:
    ThreadPool(size_t numThreads) {
        start(numThreads);
    }

    ~ThreadPool() {
        stop();
    }

    template<class T>
    auto enqueue(T task) -> std::future<decltype(task())> {
        auto wrapper = std::make_shared<std::packaged_task<decltype(task())()>>(std::move(task));
        {
            std::unique_lock<std::mutex> lock{eventMutex};
            tasks.emplace([=] {
                (*wrapper)();
            });
        }
        eventVar.notify_one();
        return wrapper->get_future();
    }

private:
    std::vector<std::thread> threads;
    std::condition_variable eventVar;

    std::mutex eventMutex;
    bool stopping = false;

    std::queue<std::function<void()>> tasks;

    void start(size_t numThreads) {
        for (auto i = 0u; i < numThreads; ++i) {
            threads.emplace_back([=] {
                while (true) {
                    std::function<void()> task;

                    {
                        std::unique_lock<std::mutex> lock{eventMutex};

                        eventVar.wait(lock, [=] { return stopping || !tasks.empty(); });

                        if (stopping && tasks.empty())
                            break;

                        task = std::move(tasks.front());
                        tasks.pop();
                    }

                    try {
                        task();
                    } catch (const std::exception &e) {
                        continue;
                    }
                }
            });
        }
    }

    void stop() noexcept {
        {
            std::unique_lock<std::mutex> lock{eventMutex};
            stopping = true;
        }

        eventVar.notify_all();

        for (auto &thread : threads)
            thread.join();
    }
};

// 全局线程池实例
ThreadPool pool(5);

HOOK(void, Input, void *thiz, void *ex_ab, void *ex_ac){ 
    try {
        origInput(thiz, ex_ab, ex_ac);
        ImGui_ImplAndroid_HandleInputEvent((AInputEvent *)thiz); 
    } catch (const std::exception &e) {
        return;
    }
}

void (*Screen_SetResolution)(int width, int height, bool fullscreen);
void *(*CameraManager_get_MainCamera)() = NULL;
void *(*Camera_get_main)() = NULL;
void *(*Camera_get_current)() = NULL;
void *(*Component_get_transform)(void *instance) = NULL;
Vector3 (*Transform_get_position)(void *instance) = NULL;
void *(*GameObject_get_transform)(void *instance) = NULL;
Vector3 (*Camera_WorldToScreen)(void *camera, Vector3 position) = NULL;
MonoArray<void**>*(*Object_FindObjectsOfType)(void*) = NULL;
void *(*Type_GetTypeName)(MonoString* typeStr) = NULL;
MonoArray<void**>*(*GameObject_FindGameObjectsWithTag)(MonoString*) = NULL;
bool *(*Object_IsNativeObjectAlive)(void *object) = NULL;
void *(*GameObject_get_gameObject)(void *original) = NULL;
void *(*Object_Destroy)(void* obj) = NULL;

bool m_CachedPtr(void *unity_obj) {
    return (unity_obj != nullptr && (*(uintptr_t*)((uintptr_t)unity_obj + 0x8))); 
}

Vector3 Transform_getPosition(void *transform) {  
    return Transform_get_position(Component_get_transform(transform));
} 

Vector3 GameObject_getPosition(void *transform) {  
    return Transform_get_position(GameObject_get_transform(transform));
} 

float espOffsetX = 0.0f;
float espOffsetY = 0.0f;

void ShowMenu() {
    ImGuiIO &io = ImGui::GetIO();
    if (ImGui::Begin("绘制", 0, ImGuiWindowFlags_NoSavedSettings)) {
        if (ImGui::BeginTabBar("", ImGuiTabBarFlags_FittingPolicyScroll)) {      
            if (ImGui::BeginTabItem("菜单")) {              
                ImGui::Checkbox("开启", &isESP);             
                ImGui::Checkbox("射线", &isESPLine);           
                ImGui::Checkbox("方框", &isESPBox);             
                ImGui::Checkbox("距离", &isESPDistance);             
                ImGui::Checkbox("数量", &isESPObjectsCount);
                ImGui::SliderFloat("水平偏移", &espOffsetX, -1000.0f, 1000.0f);
                ImGui::SliderFloat("垂直偏移", &espOffsetY, -1000.0f, 1000.0f);
                ImGui::EndTabItem();                    
            }
            ImGui::Separator();
            ImGui::Text("", 1000.0f / io.Framerate, io.Framerate);         
            ImGui::EndTabBar();
        }
    }
}

MonoArray<void**>* playersList = NULL;
void *get_type = NULL;      
void *camera = NULL;

void DrawESP(ImDrawList *draw, int screenWidth, int screenHeight) {
    std::lock_guard<std::mutex> guard(drawMutex);
    if (!bInitDone) return;

    try {
        if(isESPObjectsCount && playersList != NULL) {      
            string playerCount = to_string(playersList->getLength());
            Drawing::DrawText(30, ImVec2(screenWidth / 2, screenHeight / 2),ImColor(255,255,255,255), playerCount.c_str());   
        }

        if(isESP) {
            if(Screen_SetResolution != NULL) {
                Screen_SetResolution(screenWidth, screenHeight, true);    
            }
            
            if(Type_GetTypeName(Il2CppString::CreateMonoString("PlayerEntity,Assembly-CSharp"))) {
                get_type = Type_GetTypeName(Il2CppString::CreateMonoString("PlayerEntity,Assembly-CSharp"));     
            } 
         
            if(get_type != NULL) {
                playersList = Object_FindObjectsOfType(get_type); 
            }       
            
            if(playersList != NULL && playersList->getLength() > 0) { 
                for (int i = 0; i < playersList->getLength(); i++) {
                    auto Player = playersList->getPointer()[i];     
                     
                    if(Camera_get_current != NULL) {
                        camera = Camera_get_current();
                    }
                    if(CameraManager_get_MainCamera != NULL) {
                        camera = CameraManager_get_MainCamera(); 
                    }
                    if(Camera_get_main() != NULL) {
                        camera = Camera_get_main(); 
                    }

                    if (Player == nullptr || *(uintptr_t*)((uintptr_t)Player + 0x8) == 0 || !Tools::IsPtrValid(Player)) {
                        continue;
                    }

                    try {
                        if(Player != NULL && Object_IsNativeObjectAlive(Player) && camera != NULL && m_CachedPtr(Player)) {      
                            auto bottomPos = Vector3(Transform_getPosition(Player).X,0,Transform_getPosition(Player).Z);   
                            auto topPos = Vector3(Transform_getPosition(Player).X,2,Transform_getPosition(Player).Z); 
                            
                            auto playerBottom = Camera_WorldToScreen(camera,bottomPos);
                            auto playerTop = Camera_WorldToScreen(camera,topPos);
                                    
                            if(playerBottom.Z < 1.f) continue;
                            if(playerTop.Z < 1.f) continue;
                            
                            auto boxHeight = abs(playerTop.Y - playerBottom.Y);
                            auto boxWidth = boxHeight * 0.60f;
                            
                            auto playerRect = Rect(playerTop.X - (boxWidth / 2) + espOffsetX, (screenHeight - playerTop.Y) + espOffsetY, boxWidth, boxHeight);                                                                             
                            
                            if(isESPLine) {
                                draw->AddLine(ImVec2(screenWidth / 2, 0), ImVec2(playerTop.X, screenHeight - playerTop.Y), ImColor(255,0,0), 1);  
                            }
                            
                            if(isESPBox) {
                                Drawing::DrawBox(playerRect, 1, ImColor(255,0,0)); 
                            }
                            
                            if(isESPDistance) { 
                                char extra[30];                
                                auto distance = Vector3::Distance(Transform_getPosition(Component_get_transform(camera)),Transform_getPosition(Player));  
                                sprintf(extra, "%0.0f m", distance);          
                                Drawing::DrawText(15, ImVec2(playerRect.x + (playerRect.width / 2),playerRect.y + playerRect.height + 10.0f), ImColor(255,255,255,255), extra);   
                            }      
                        }
                    } catch (const std::exception &e) {
                        continue;
                    }            
                }
            }
        }
    } catch (const std::exception &e) {
        return;
    }
}

EGLBoolean (*old_eglSwapBuffers)(EGLDisplay dpy, EGLSurface surface);
EGLBoolean hook_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    try {
        eglQuerySurface(dpy, surface, EGL_WIDTH, &glWidth);
        eglQuerySurface(dpy, surface, EGL_HEIGHT, &glHeight);
        
        if (!g_Initialized) {
            try {
                IMGUI_CHECKVERSION();
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();

                io.DisplaySize = ImVec2((float)glWidth, (float)glHeight);

                ImGui::StyleColorsDark();

                ImGui_ImplOpenGL3_Init("#version 100");  

                ImGui::GetStyle().ScaleAllSizes(3.0f);         
                g_Initialized = true;
            } catch (const std::exception &e) {
                return EGL_FALSE;
            }
        }

        try {
            ImGuiIO &io = ImGui::GetIO();
            ImFontConfig font_cfg;
            font_cfg.SizePixels = 22.0f;
            io.Fonts->AddFontFromMemoryTTF((void *) font_v, font_v_size, 28.0f, NULL, io.Fonts->GetGlyphRangesChineseFull());
            io.Fonts->AddFontDefault(&font_cfg);

            ImGui_ImplOpenGL3_NewFrame();
            ImGui::NewFrame();

            ShowMenu();
            pool.enqueue([&] {
                DrawESP(ImGui::GetBackgroundDrawList(), glWidth, glHeight);
            }).get();
            
            ImGui::EndFrame();
            ImGui::Render();
            glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        } catch (const std::exception &e) {
            g_RestartDrawing = true;
            return EGL_FALSE;
        }

        return old_eglSwapBuffers(dpy, surface);
    } catch (const std::exception &e) {
        return EGL_FALSE;
    }
}

void initializeFunctionPointers() {
    Object_Destroy = (void *(*)(void*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Object", "Destroy", 1);
    Camera_WorldToScreen = (Vector3 (*)(void *, Vector3)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Camera", "WorldToScreenPoint", 1);
    Component_get_transform = (void *(*)(void *)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Component", "get_transform", 0);
    Transform_get_position = (Vector3 (*)(void *)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Transform", "get_position", 0);
    Object_FindObjectsOfType = (MonoArray<void**>*(*)(void*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Object", "FindObjectsOfType", 1);    
    Type_GetTypeName = (void *(*)(MonoString*)) (uintptr_t) Il2CppGetMethodOffset("mscorlib.dll", "System", "Type", "GetType", 1);           
    GameObject_get_transform = (void *(*)(void*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "GameObject", "get_transform", 0);
    Object_IsNativeObjectAlive = (bool *(*)(void*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Object", "IsNativeObjectAlive", 1);  
    GameObject_FindGameObjectsWithTag = (MonoArray<void**>*(*)(MonoString*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "GameObject", "FindGameObjectsWithTag", 1);
    Camera_get_main = (void *(*)()) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Camera", "get_main", 0);
    Camera_get_current = (void *(*)()) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Camera", "get_current", 0);
    CameraManager_get_MainCamera = (void *(*)()) (uintptr_t) Il2CppGetMethodOffset("Assembly-CSharp.dll", "", "CameraManager", "get_MainCamera", 0);
    GameObject_get_gameObject = (void *(*)(void*)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "GameObject", "get_gameObject", 0); 
    Screen_SetResolution = (void (*)(int, int, bool)) (uintptr_t) Il2CppGetMethodOffset("UnityEngine.dll", "UnityEngine", "Screen", "SetResolution", 1);
}

void restartDrawing() {
    while (true) {
        if (g_RestartDrawing) {
            std::lock_guard<std::mutex> guard(drawMutex);
            g_Initialized = false;
            g_RestartDrawing = false;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

void *hack_thread(void *) {
    std::thread(restartDrawing).detach();
    
    do {
        std::this_thread::sleep_for(std::chrono::seconds(1));
    } while (!isLibraryLoaded(libName));
    
    Il2CppAttach();
    std::this_thread::sleep_for(std::chrono::seconds(5));
    
    initializeFunctionPointers();

    pool.enqueue([] {
        auto p_eglSwapBuffers = (uintptr_t)dlsym(RTLD_NEXT, "eglSwapBuffers");
        DobbyHook((void *)p_eglSwapBuffers, (void *)hook_eglSwapBuffers, (void **)&old_eglSwapBuffers);  
        bInitDone = true;
    });
    
    return NULL;
}

#endif
