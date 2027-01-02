#include "JavaSource.hpp"

#include <basalt/wire/java/JavaMachine.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace basalt::wire::java {
namespace {
using CreateVm = jint (*)(JavaVM**, void**, void*);

constexpr std::chrono::seconds kDestroyBudget{5};

// -Xrs leaves the shutdown signals to the process, and the reaper's default stack is too small next to our TLS
constexpr std::array<std::string_view, 6> kHotSpotOptions{"-Xrs",
                                                          "-XX:+PerfDisableSharedMem",
                                                          "-Djava.awt.headless=true",
                                                          "--enable-native-access=ALL-UNNAMED",
                                                          "--sun-misc-unsafe-memory-access=allow",
                                                          "-Djdk.lang.processReaperUseDefaultStackSize=true"};

[[nodiscard]] std::string joined(const std::vector<std::string>& paths) {
    std::string out;
    for (const std::string& path : paths) {
        if (!out.empty()) {
#ifdef _WIN32
            out += ';';
#else
            out += ':';
#endif
        }
        out += path;
    }
    return out;
}

[[nodiscard]] jobject systemClassLoader(JNIEnv* env) {
    jclass type = env->FindClass("java/lang/ClassLoader");
    jmethodID get =
        type == nullptr ? nullptr : env->GetStaticMethodID(type, "getSystemClassLoader", "()Ljava/lang/ClassLoader;");
    jobject loader = get == nullptr ? nullptr : env->CallStaticObjectMethod(type, get);
    env->ExceptionClear();
    return loader == nullptr ? nullptr : env->NewGlobalRef(loader);
}

// A native thread attaches to HotSpot without one, and plugins expect the one every Java thread starts with
void setContextLoader(JNIEnv* env, jobject loader) {
    jclass type = env->FindClass("java/lang/Thread");
    jmethodID current = env->GetStaticMethodID(type, "currentThread", "()Ljava/lang/Thread;");
    jmethodID set = env->GetMethodID(type, "setContextClassLoader", "(Ljava/lang/ClassLoader;)V");
    jobject thread = env->CallStaticObjectMethod(type, current);
    env->CallVoidMethod(thread, set, loader);
    env->ExceptionClear();
    env->DeleteLocalRef(thread);
    env->DeleteLocalRef(type);
}

#ifndef _WIN32
// The loader takes these for the names Java asks for, whose own search never looks in this folder
void loadBundledLibraries(const std::filesystem::path& folder) {
    std::error_code error;
    std::vector<std::filesystem::path> waiting;
    for (std::filesystem::directory_iterator it{folder, error}; !error && it != std::filesystem::directory_iterator{};
         it.increment(error)) {
        if (!it->is_symlink()) {
            waiting.push_back(it->path());
        }
    }
    // Each one needs the ones it links to first, so go round until a round loads nothing
    while (std::erase_if(waiting, [](const std::filesystem::path& path) {
               return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL) != nullptr;
           }) != 0) {
    }
}
#endif
} // namespace

JavaMachine::~JavaMachine() = default;

std::expected<std::unique_ptr<JavaMachine>, JavaMachineError> JavaMachine::create(const JavaMachineOptions& options) {
#ifdef _WIN32
    if (options.engine == JavaEngine::HotSpot) {
        // jvm.dll needs the C runtime that Java ships in bin/, one folder above it
        SetDllDirectoryW(std::filesystem::path{options.libjvm}.parent_path().parent_path().c_str());
    }
    HMODULE module = LoadLibraryW(std::filesystem::path{options.libjvm}.c_str());
    if (module == nullptr) {
        return std::unexpected(
            JavaMachineError{"cannot load " + options.libjvm + ": error " + std::to_string(GetLastError())});
    }
    void* library = module;
    void* symbol = reinterpret_cast<void*>(GetProcAddress(module, "JNI_CreateJavaVM"));
#else
    if (options.engine == JavaEngine::HotSpot) {
        loadBundledLibraries(std::filesystem::path{options.libjvm}.parent_path().parent_path() / kBundledFolder);
        if (const auto named = nameLibjvm(options.libjvm); !named.has_value()) {
            return std::unexpected(JavaMachineError{"cannot load " + options.libjvm + ": " + named.error()});
        }
    }
    void* library = dlopen(options.libjvm.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        return std::unexpected(JavaMachineError{"cannot load " + options.libjvm + ": " + dlerror()});
    }
    void* symbol = dlsym(library, "JNI_CreateJavaVM");
#endif
    if (symbol == nullptr) {
        return std::unexpected(JavaMachineError{options.libjvm + " has no JNI_CreateJavaVM"});
    }
    CreateVm create = nullptr;
    static_assert(sizeof(create) == sizeof(symbol));
    __builtin_memcpy(&create, &symbol, sizeof(create));

    std::vector<std::string> texts{"-Djava.class.path=" + joined(options.classpath)};
    if (options.engine == JavaEngine::Shim) {
        texts.push_back("-Xbootclasspath:" + options.bootClasspath);
        texts.push_back("-Dshim.bootstrap=" + options.libjvm);
        if (const char* heapMb = std::getenv("BASALT_SHIM_HEAP"); heapMb != nullptr) {
            texts.push_back(std::string{"-Xmx"} + heapMb + "m");
        }
    } else {
        texts.insert(texts.end(), kHotSpotOptions.begin(), kHotSpotOptions.end());
    }
    texts.insert(texts.end(), options.options.begin(), options.options.end());
    std::vector<JavaVMOption> vmOptions(texts.size());
    for (std::size_t index = 0; index < texts.size(); ++index) {
        vmOptions[index].optionString = texts[index].data();
    }
    JavaVMInitArgs args{};
    args.version = JNI_VERSION_1_8;
    args.nOptions = static_cast<jint>(vmOptions.size());
    args.options = vmOptions.data();

    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    const char* current = std::setlocale(LC_ALL, nullptr);
    const std::string locale = current == nullptr ? "C" : current;
    const jint status = create(&vm, reinterpret_cast<void**>(&env), &args);
    // HotSpot takes the user's locale for the whole process, which would turn our decimal points into commas
    std::setlocale(LC_ALL, locale.c_str());
    if (status != JNI_OK) {
        return std::unexpected(
            JavaMachineError{"JNI_CreateJavaVM failed with code " + std::to_string(status), status == JNI_EINVAL});
    }
    jobject loader = nullptr;
    if (options.engine == JavaEngine::HotSpot) {
        loader = systemClassLoader(env);
        // The creator is no daemon until it attaches again through env(), and the end would wait for it
        vm->DetachCurrentThread();
    }
    return std::make_unique<JavaMachine>(Key{}, library, vm, options.engine, loader);
}

namespace {
// A connection thread attaches on first use and must leave the VM before it exits.
std::atomic<bool> gDestroyed{false};
std::atomic<bool> gStopping{false};
std::atomic<bool> gLeftRunning{false};

struct Attachment {
    JavaVM* vm = nullptr;

    Attachment() = default;
    Attachment(const Attachment&) = delete;
    Attachment& operator=(const Attachment&) = delete;

    ~Attachment() {
        if (vm != nullptr && !gStopping.load()) {
            vm->DetachCurrentThread();
        }
    }
};

thread_local Attachment tAttachment;
} // namespace

bool JavaMachine::leftRunning() { return gLeftRunning.load(); }

void JavaMachine::markLeftRunning() { gLeftRunning.store(true); }

void JavaMachine::beginShutdown() { gStopping.store(true); }

void JavaMachine::destroy() {
    if (gDestroyed.exchange(true)) {
        return;
    }
    if (engine_ == JavaEngine::Shim) {
        vm_->DestroyJavaVM();
        return;
    }
    // HotSpot waits here for every thread a plugin left behind, however long that takes
    std::promise<void> done;
    std::future<void> finished = done.get_future();
    std::thread{[vm = vm_, ended = std::move(done)]() mutable {
        vm->DestroyJavaVM();
        ended.set_value();
    }}.detach();
    if (finished.wait_for(kDestroyBudget) != std::future_status::ready) {
        markLeftRunning();
    }
}

JNIEnv* JavaMachine::env() const {
    JNIEnv* env = nullptr;
    if (gDestroyed.load()) {
        return nullptr;
    }
    const jint status = vm_->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8);
    if (status == JNI_OK) {
        return env;
    }
    // Only detached native threads become ours to detach at thread exit.
    if (status != JNI_EDETACHED) {
        return nullptr;
    }
    if (vm_->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&env), nullptr) != JNI_OK) {
        return nullptr;
    }

    tAttachment.vm = vm_;
    if (contextLoader_ != nullptr) {
        setContextLoader(env, contextLoader_);
    }
    return env;
}
} // namespace basalt::wire::java
