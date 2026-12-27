#include <basalt/wire/common/Uuid.hpp>
#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/packs/Pack.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    namespace packs = basalt::wire::packs;
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() != 3) {
        std::fputs("usage: basalt-pack-convert <in.zip> <out.zip> <protocol|bedrock>\n", stderr);
        return 2;
    }
    auto bytes = basalt::wire::io::fileIO::readBytes(args[0]);
    if (!bytes) {
        std::fputs("cannot read the input\n", stderr);
        return 1;
    }
    const auto source = packs::readArchive(std::move(*bytes));
    if (!source) {
        std::fprintf(stderr, "%s\n", source.error().c_str());
        return 1;
    }
    packs::Conversion result;
    if (args[2] == "bedrock") {
        result = packs::toBedrock(*source, {.name = args[0],
                                            .uuid = basalt::wire::common::Uuid::random().toString(),
                                            .moduleUuid = basalt::wire::common::Uuid::random().toString()});
    } else {
        result = packs::toJava(*source, packs::javaPackFormat(std::atoi(args[2].c_str())));
    }
    for (const std::string& note : result.notes) {
        std::printf("note: %s\n", note.c_str());
    }
    if (!basalt::wire::io::fileIO::writeBytes(args[1], packs::writeArchive(result.pack))) {
        std::fputs("cannot write the output\n", stderr);
        return 1;
    }
    return 0;
}
