#include <basalt/wire/java/JavaInstall.hpp>
#include <basalt/wire/java/JavaStart.hpp>

#include <format>
#include <utility>

namespace basalt::wire::java {
std::expected<std::unique_ptr<JavaMachine>, std::string> startJava(const JavaStartRequest& request,
                                                                   const common::Logger& logger) {
    std::string failures;
    const auto failed = [&failures](const std::string& why) { failures += (failures.empty() ? "" : "; ") + why; };
    bool badOptions = false;
    const auto tryHotSpot = [&](const JavaInstall& install) -> std::unique_ptr<JavaMachine> {
        JavaMachineOptions options{.engine = JavaEngine::HotSpot,
                                   .libjvm = install.libjvm.string(),
                                   .bootClasspath = {},
                                   .classpath = request.classpath,
                                   .options = request.hotspotOptions};
        options.options.insert(options.options.end(), request.choice.options.begin(), request.choice.options.end());
        auto machine = JavaMachine::create(options);
        if (!machine.has_value()) {
            // A typo of the operator must be read, not answered with a download or a slower machine
            badOptions = machine.error().badOptions && !request.choice.options.empty();
            failed(badOptions ? "Java refused the java-options of the configuration (it says why above)"
                              : install.home.string() + ": " + machine.error().message);
            return nullptr;
        }
        logger.info([&install] {
            return std::format("Running Java {} ({}) from {}.", install.version,
                               install.vendor.empty() ? "unknown vendor" : install.vendor, install.home.string());
        });
        return std::move(*machine);
    };

    const std::string& runtime = request.choice.runtime;
    const bool automatic = runtime == "auto";
    if (!common::JavaChoice::isNamed(runtime)) {
        const std::expected<JavaInstall, std::string> install = inspectJavaHome(runtime);
        if (!install.has_value()) {
            failed(install.error());
        } else if (auto machine = tryHotSpot(*install)) {
            return machine;
        }
    }
    if (automatic || runtime == "system") {
        const std::vector<JavaInstall> installed = findInstalledJava();
        for (const JavaInstall& install : installed) {
            if (auto machine = tryHotSpot(install)) {
                return machine;
            }
            if (badOptions) {
                return std::unexpected(failures);
            }
        }
        if (installed.empty()) {
            failed(std::format("no usable Java {} is installed", kJavaFeature));
        }
    }
    if (automatic || runtime == "download") {
        const std::expected<JavaInstall, std::string> install = portableJava(request.cache, logger);
        if (!install.has_value()) {
            failed(install.error());
        } else if (auto machine = tryHotSpot(*install)) {
            return machine;
        }
    }
    if (badOptions) {
        return std::unexpected(failures);
    }
    if (!request.shim.has_value()) {
        return std::unexpected(failures.empty() ? std::string{"Basalt Shim is not available"} : failures);
    }
    if (!failures.empty()) {
        logger.warn([&failures] {
            return "Java plugins will run on Basalt Shim, which is much slower than a regular Java: " + failures + ".";
        });
    }
    auto shim = JavaMachine::create({.engine = JavaEngine::Shim,
                                     .libjvm = request.shim->libjvm,
                                     .bootClasspath = request.shim->bootClasspath,
                                     .classpath = request.classpath,
                                     .options = {}});
    if (!shim.has_value()) {
        failed("Basalt Shim: " + shim.error().message);
        return std::unexpected(failures);
    }
    return std::move(*shim);
}
} // namespace basalt::wire::java
