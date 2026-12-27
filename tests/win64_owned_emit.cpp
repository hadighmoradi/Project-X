#include "xfrontend/win64_cleanup_codegen.hpp"
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    using namespace xfrontend;
    if (argc != 3) return 1;
    const auto parsed = parse_source(R"(
        module Owned;
        public function Fail() returns int { throw FileException(); }
        public function Caught(take Unique[Device] first, take Unique[Device] second,
                               take Unique[Device] third) returns int {
            try {
                Unique[Device] local = first.Take();
                Unique[Device] nested = second.Take();
                return Fail();
            } catch (FileException err) { return 51; }
        }
        public function Normal(take Unique[Device] first, take Unique[Device] second) returns int {
            Unique[Device] local = first.Take();
            return 52;
        }
        public function Escape(take Unique[Device] first, take Unique[Device] second) returns int {
            try {
                Unique[Device] local = first.Take();
                throw InvalidArgument();
            } catch { throw; }
        }
    )");
    if (!parsed.succeeded()) return 2;
    const std::vector<DropRoutineContract> contracts{{"Device", DropRoutineKind::Destructor, "Destroy"}};
    DropCallableSymbol symbol;
    symbol.linkage = DropSymbolLinkage::External;
    symbol.name = "Destroy";
    symbol.symbol_id = symbol.linkage_name = "drop_device";
    symbol.receiver_type = symbol.resource_type = "Device";
    const auto emitted = emit_win64_owned_exception_sections(parsed.unit, contracts, {symbol});
    if (!emitted.succeeded()) {
        for (const auto& error : emitted.diagnostics)
            std::cerr << error.code << ": " << error.message << '\n';
        return 3;
    }
    const auto missing = emit_win64_owned_exception_sections(parsed.unit, contracts, {});
    if (missing.succeeded() || !missing.object_file.sections.empty() ||
        missing.diagnostics.front().code != "XABI0001") return 4;
    const auto binary = write_binary_object(emitted.object_file);
    if (!binary.succeeded()) return 5;
    std::ofstream object(argv[1], std::ios::binary);
    object.write(reinterpret_cast<const char*>(binary.bytes.data()), binary.bytes.size());
    std::ofstream header(argv[2]);
    for (const auto& item : emitted.symbol_table.symbols)
        header << "#pragma comment(linker, \"/alternatename:owned_" << item.canonical_source_name
               << "=" << item.mangled_name << "\")\n";
    return object && header ? 0 : 6;
}
