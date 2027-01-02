#pragma once

#include <cstdint>
#include <expected>
#include <jni.h>
#include <memory>
#include <string>
#include <vector>

namespace basalt::wire::java {
enum class JavaEngine : std::uint8_t { HotSpot, Shim };

struct JavaMachineOptions {
    JavaEngine engine = JavaEngine::HotSpot;
    std::string libjvm;
    /// Shim's own class library; HotSpot finds its modules next to libjvm.
    std::string bootClasspath;
    std::vector<std::string> classpath;
    /// Passed to the machine as they are, after the ones it always gets.
    std::vector<std::string> options;
};

struct JavaMachineError {
    std::string message;
    /// The machine itself is fine and refused its options.
    bool badOptions = false;
};

class JavaMachine {
    struct Key {};

public:
    JavaMachine(Key, void* library, JavaVM* vm, JavaEngine engine, jobject contextLoader)
        : library_(library), vm_(vm), engine_(engine), contextLoader_(contextLoader) {}

    JavaMachine(const JavaMachine&) = delete;
    JavaMachine& operator=(const JavaMachine&) = delete;
    JavaMachine(JavaMachine&&) = delete;
    JavaMachine& operator=(JavaMachine&&) = delete;
    ~JavaMachine();

    [[nodiscard]] static std::expected<std::unique_ptr<JavaMachine>, JavaMachineError>
    create(const JavaMachineOptions& options);

    [[nodiscard]] JavaVM* vm() const noexcept { return vm_; }

    /// True when Java threads outlived the shutdown, so the VM could not be destroyed and the process must _Exit.
    [[nodiscard]] static bool leftRunning();
    static void markLeftRunning();

    /// Threads that exit from now on stay attached: detaching while Java still runs aborts the VM.
    void beginShutdown();

    /// Destroys the VM from the calling thread; no thread may use JNI afterwards, and env() returns null.
    void destroy();

    /// The environment of the calling thread, attaching it to the VM on first use.
    [[nodiscard]] JNIEnv* env() const;

private:
    [[maybe_unused]] void* library_;
    JavaVM* vm_;
    JavaEngine engine_;
    jobject contextLoader_;
};
} // namespace basalt::wire::java
