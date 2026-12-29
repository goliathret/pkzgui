#include "mod/wasm_summary.h"
#include <array>
#include <stdexcept>

namespace
{
    enum Section : uint8_t
    {
        kImports = 2,
        kFunctions = 3,
        kExports = 7,
    };

    constexpr std::array<const char*, 5> kKinds = {"function", "table", "memory", "global", "tag"};

    class Reader
    {
    public:
        Reader(const uint8_t* begin, const uint8_t* end) : at(begin), end(end) {}

        bool IsDone() const { return at == end; }

        uint8_t Byte()
        {
            if (IsDone())
                throw std::runtime_error("The WebAssembly file is truncated.");
            return *at++;
        }

        uint32_t Number()
        {
            uint64_t value = 0;
            for (int shift = 0; shift < 35; shift += 7)
            {
                const uint8_t byte = Byte();
                value |= uint64_t(byte & 0x7F) << shift;
                if (!(byte & 0x80))
                    return uint32_t(value);
            }
            throw std::runtime_error("The WebAssembly file has an invalid number.");
        }

        Reader Part(uint32_t size)
        {
            if (size > size_t(end - at))
                throw std::runtime_error("The WebAssembly file is truncated.");
            const uint8_t* start = at;
            at += size;
            return {start, at};
        }

        std::string Text()
        {
            const Reader part = Part(Number());
            return {part.at, part.end};
        }

        void SkipLimits()
        {
            const uint8_t flags = Byte();
            Number();
            if (flags & 1)
                Number();
        }

        void SkipImportType(uint8_t kind)
        {
            switch (kind)
            {
            case 0:
                Number();
                break;
            case 1:
                Byte();
                SkipLimits();
                break;
            case 2:
                SkipLimits();
                break;
            case 3:
                Byte();
                Byte();
                break;
            case 4:
                Byte();
                Number();
                break;
            default:
                throw std::runtime_error("The WebAssembly file has an unknown import.");
            }
        }

    private:
        const uint8_t* at;
        const uint8_t* end;
    };

    std::string Line(const std::string& name, uint8_t kind)
    {
        return "  " + name + "  (" + (kind < kKinds.size() ? kKinds[kind] : "unknown") + ")\n";
    }
}

std::string SummarizeWasm(const std::vector<uint8_t>& bytes)
{
    constexpr size_t kHeaderSize = 8;
    if (bytes.size() < kHeaderSize)
        throw std::runtime_error("The WebAssembly file is truncated.");
    Reader file(bytes.data() + kHeaderSize, bytes.data() + bytes.size());
    std::string imports, exports;
    uint32_t importCount = 0, exportCount = 0, functionCount = 0;
    while (!file.IsDone())
    {
        const uint8_t id = file.Byte();
        Reader section = file.Part(file.Number());
        if (id == kFunctions)
            functionCount = section.Number();
        else if (id == kImports)
        {
            importCount = section.Number();
            for (uint32_t i = 0; i < importCount; ++i)
            {
                const std::string module = section.Text(), name = section.Text();
                const uint8_t kind = section.Byte();
                section.SkipImportType(kind);
                imports += Line(module + "." + name, kind);
            }
        }
        else if (id == kExports)
        {
            exportCount = section.Number();
            for (uint32_t i = 0; i < exportCount; ++i)
            {
                const std::string name = section.Text();
                const uint8_t kind = section.Byte();
                section.Number();
                exports += Line(name, kind);
            }
        }
    }
    return "WebAssembly version " + std::to_string(bytes[4]) + "\n" + std::to_string(functionCount) +
           " functions of its own\n\nExports (" + std::to_string(exportCount) + ")\n" + exports + "\nImports (" +
           std::to_string(importCount) + ")\n" + imports;
}
