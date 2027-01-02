#include "JavaSource.hpp"

#if defined(__linux__) && !defined(__GLIBC__) && !defined(__ANDROID__)
#include <array>
#include <cstddef>
#include <dlfcn.h>
#include <elf.h>
#include <sys/mman.h>
#include <unistd.h>

namespace basalt::wire::java {
namespace {
// An empty library whose only content is that it needs libjvm.so and where to search for it
struct Anchor {
    Elf64_Ehdr header{};
    std::array<Elf64_Phdr, 2> segments{};
    std::array<Elf64_Dyn, 8> dynamic{};
    Elf64_Sym symbol{};
    std::array<Elf64_Word, 4> hash{1, 1, 0, 0};
};

[[nodiscard]] std::string anchorFor(const std::string& folder) {
    std::string strings{'\0'};
    const std::size_t needed = strings.size();
    strings += "libjvm.so";
    strings += '\0';
    const std::size_t search = strings.size();
    strings += folder;
    strings += '\0';

    Anchor anchor;
    const std::size_t size = sizeof(Anchor) + strings.size();
    __builtin_memcpy(anchor.header.e_ident, ELFMAG, SELFMAG);
    anchor.header.e_ident[EI_CLASS] = ELFCLASS64;
    anchor.header.e_ident[EI_DATA] = ELFDATA2LSB;
    anchor.header.e_ident[EI_VERSION] = EV_CURRENT;
    anchor.header.e_type = ET_DYN;
#ifdef __aarch64__
    anchor.header.e_machine = EM_AARCH64;
#else
    anchor.header.e_machine = EM_X86_64;
#endif
    anchor.header.e_version = EV_CURRENT;
    anchor.header.e_phoff = offsetof(Anchor, segments);
    anchor.header.e_ehsize = sizeof(Elf64_Ehdr);
    anchor.header.e_phentsize = sizeof(Elf64_Phdr);
    anchor.header.e_phnum = anchor.segments.size();

    Elf64_Phdr& load = anchor.segments[0];
    load.p_type = PT_LOAD;
    load.p_flags = PF_R;
    load.p_filesz = load.p_memsz = size;
    load.p_align = 0x10000;
    Elf64_Phdr& dynamic = anchor.segments[1];
    dynamic.p_type = PT_DYNAMIC;
    dynamic.p_flags = PF_R;
    dynamic.p_offset = dynamic.p_vaddr = offsetof(Anchor, dynamic);
    dynamic.p_filesz = dynamic.p_memsz = sizeof(anchor.dynamic);
    dynamic.p_align = alignof(Elf64_Dyn);

    anchor.dynamic = {{{DT_NEEDED, {needed}},
                       {DT_RUNPATH, {search}},
                       {DT_HASH, {offsetof(Anchor, hash)}},
                       {DT_SYMTAB, {offsetof(Anchor, symbol)}},
                       {DT_SYMENT, {sizeof(Elf64_Sym)}},
                       {DT_STRTAB, {sizeof(Anchor)}},
                       {DT_STRSZ, {strings.size()}},
                       {DT_NULL, {0}}}};

    std::string file(sizeof(Anchor), '\0');
    __builtin_memcpy(file.data(), &anchor, sizeof(Anchor));
    return file + strings;
}
} // namespace

// musl forgets the name of a library opened by its path, and HotSpot ends the process when its own miss libjvm.so
std::expected<void, std::string> nameLibjvm(const std::filesystem::path& libjvm) {
    const std::string file = anchorFor(libjvm.parent_path().string());
    const int descriptor = memfd_create("basalt-libjvm", MFD_CLOEXEC);
    if (descriptor < 0) {
        return std::unexpected("no memory file for the library name");
    }
    const bool written = write(descriptor, file.data(), file.size()) == static_cast<ssize_t>(file.size());
    const std::string path = "/proc/self/fd/" + std::to_string(descriptor);
    void* library = written ? dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL) : nullptr;
    const char* reason = library == nullptr && written ? dlerror() : nullptr;
    close(descriptor);
    if (library == nullptr) {
        return std::unexpected(reason == nullptr ? "could not write the library name" : reason);
    }
    return {};
}
} // namespace basalt::wire::java
#else
namespace basalt::wire::java {
std::expected<void, std::string> nameLibjvm(const std::filesystem::path& /*libjvm*/) { return {}; }
} // namespace basalt::wire::java
#endif
