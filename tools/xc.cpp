// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
//
// xc — Project X native compiler driver (Windows x64, direct AMD64 backend).
//
// Pipeline: parse -> whole-program semantic/module analysis -> direct AMD64
// COFF codegen -> platform linker (link.exe) -> PE32+ executable.
//
// Usage:
//   xc [options] <input.src> [more.src ...]
//
// Options:
//   -o <path>          Output executable path (default: first input stem + .exe)
//   --emit-obj <path>  Also write the generated COFF object
//   --obj-only         Stop after COFF object emission; do not invoke the linker
//   --linker <path>    Linker executable (default: link.exe from PATH)
//   --keep-obj         Keep the intermediate .obj next to the output
//   -h, --help         Show this help
//   --version          Show compiler version

#include "xfrontend/lexer.hpp"
#include "xfrontend/parser.hpp"
#include "xfrontend/native_program_pipeline.hpp"
#include "xfrontend/system_linker.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <process.h>
#define XC_SPAWN _spawnvp
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace {

constexpr const char* kVersion = "xc 0.1.0 (Project X direct AMD64 backend)";

struct Options {
    std::vector<std::string> inputs;
    std::string output;
    std::string emit_obj;
    std::string linker;
    bool obj_only = false;
    bool keep_obj = false;
};

void print_usage() {
    std::cout <<
        "xc — Project X native compiler driver\n"
        "\n"
        "usage: xc [options] <input.src> [more.src ...]\n"
        "\n"
        "  -o <path>          output executable (default: <first-input>.exe)\n"
        "  --emit-obj <path>  also write the generated COFF object\n"
        "  --obj-only         stop after COFF emission; do not link\n"
        "  --linker <path>    linker executable (default: link.exe on PATH)\n"
        "  --keep-obj         keep the intermediate object next to the output\n"
        "  -h, --help         show this help\n"
        "  --version          show compiler version\n";
}

bool read_text_file(const std::string& path, std::string& out) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return true;
}

bool write_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(output);
}

void report(const std::string& file, const xfrontend::Diagnostic& diagnostic) {
    std::cerr << file << ':' << diagnostic.span.start.line << ':'
              << diagnostic.span.start.column << ": error "
              << diagnostic.code << ": " << diagnostic.message << '\n';
}

bool find_entry_symbol(const xfrontend::X64CodegenResult& codegen, std::string& mangled) {
    for (const auto& symbol : codegen.native_object.symbol_table.symbols) {
        if (symbol.canonical_source_name == "main" && !symbol.mangled_name.empty()) {
            mangled = symbol.mangled_name;
            return true;
        }
    }
    return false;
}

std::string stem_of(const std::string& path) {
    return std::filesystem::path(path).stem().string();
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value_for = [&](const char* name, std::string& target) {
            if (i + 1 >= argc) {
                std::cerr << "xc: " << name << " requires a value\n";
                return false;
            }
            target = argv[++i];
            return true;
        };
        if (arg == "-h" || arg == "--help") { print_usage(); return 0; }
        else if (arg == "--version") { std::cout << kVersion << '\n'; return 0; }
        else if (arg == "-o") { if (!value_for("-o", options.output)) return 2; }
        else if (arg == "--emit-obj") { if (!value_for("--emit-obj", options.emit_obj)) return 2; }
        else if (arg == "--linker") { if (!value_for("--linker", options.linker)) return 2; }
        else if (arg == "--obj-only") { options.obj_only = true; }
        else if (arg == "--keep-obj") { options.keep_obj = true; }
        else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "xc: unknown option '" << arg << "'\n";
            return 2;
        }
        else { options.inputs.push_back(arg); }
    }

    if (options.inputs.empty()) { print_usage(); return 2; }

    // 1. Parse every translation unit.
    std::vector<xfrontend::NativeProgramModuleInput> modules;
    bool parse_failed = false;
    for (const auto& path : options.inputs) {
        std::string source;
        if (!read_text_file(path, source)) {
            std::cerr << path << ": error XC0001: cannot read input file\n";
            return 3;
        }
        auto parsed = xfrontend::parse_source(source);
        if (!parsed.succeeded()) {
            parse_failed = true;
            for (const auto& diagnostic : parsed.diagnostics) report(path, diagnostic);
            continue;
        }
        // A program file may omit `module Name;` (syntax spec: `function Main()`
        // stands alone). Its module name is then the file name without extension,
        // so other files can still `import` it by that name.
        if (parsed.unit.module_name.empty()) {
            const std::string stem = stem_of(path);
            const auto name = xfrontend::lex_source(stem);
            if (!name.succeeded() || name.tokens.size() != 2U ||
                name.tokens.front().kind != xfrontend::TokenKind::Identifier ||
                name.tokens.front().lexeme != stem) {
                std::cerr << path << ":1:1: error XC0006: file has no 'module' declaration and its name '"
                          << stem << "' is not a valid module name; add 'module Name;' or rename the file\n";
                parse_failed = true;
                continue;
            }
            parsed.unit.module_name = stem;
        }
        modules.push_back(xfrontend::NativeProgramModuleInput{
            stem_of(path), std::make_shared<const xfrontend::CompilationUnit>(std::move(parsed.unit))});
    }
    if (parse_failed) return 1;

    // 2. Whole-program analysis + direct AMD64 COFF codegen.
    const auto build = xfrontend::compile_x64_coff_program(
        modules, xfrontend::X64CodegenOptions{"xc-program",
                                              xfrontend::make_coff_x86_64_object_target()});
    if (!build.diagnostics.empty()) {
        for (const auto& diagnostic : build.diagnostics) report(options.inputs.front(), diagnostic);
        return 1;
    }
    if (!build.succeeded() || build.modules.empty()) {
        std::cerr << "xc: error XC0002: code generation produced no module output\n";
        return 1;
    }

    // 3. Entry symbol.
    std::string entry;
    for (const auto& module : build.modules) {
        if (find_entry_symbol(module.codegen, entry)) break;
    }
    if (entry.empty()) {
        std::cerr << "xc: error XC0003: no 'public function Main' entry point was found\n";
        return 1;
    }

    // 4. Write object bytes.
    const std::filesystem::path output =
        options.output.empty()
            ? std::filesystem::path(stem_of(options.inputs.front()) + ".exe")
            : std::filesystem::path(options.output);
    const std::filesystem::path obj_path =
        options.emit_obj.empty()
            ? output.parent_path() / (output.stem().string() + ".obj")
            : std::filesystem::path(options.emit_obj);

    std::vector<std::string> object_paths;
    for (std::size_t index = 0; index < build.modules.size(); ++index) {
        const std::filesystem::path path =
            build.modules.size() == 1U
                ? obj_path
                : std::filesystem::path(obj_path.stem().string() + "_" +
                                        std::to_string(index) + ".obj");
        const auto& bytes = build.modules[index].codegen.object_bytes;
        if (bytes.empty() || !write_bytes(path, bytes)) {
            std::cerr << "xc: error XC0004: cannot write object '" << path.string() << "'\n";
            return 4;
        }
        object_paths.push_back(path.string());
    }

    const auto cleanup_objects = [&]() {
        if (options.keep_obj || !options.emit_obj.empty()) return;
        for (const auto& path : object_paths) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    };

    std::cout << "xc: parsed " << modules.size() << " module(s), entry '" << entry << "'\n";

    if (options.obj_only) {
        std::cout << "xc: wrote " << object_paths.front() << " (object only)\n";
        return 0;
    }

    // 5. Link to PE32+ with the platform linker.
    xfrontend::SystemLinkerRequest request;
    request.kind = xfrontend::SystemLinkerKind::MsvcLink;
    request.executable = options.linker;
    request.output_path = output.string();
    request.entry_symbol = entry;
    request.object_paths = object_paths;
    request.disable_default_libraries = true;
    request.console_subsystem = true;
    bool needs_runtime = false;
    for (const auto& module : build.modules) {
        for (const auto& symbol : module.codegen.native_object.object_file.symbols) {
            if (!symbol.defined && symbol.name == "__x_eh_personality") needs_runtime = true;
        }
    }
    if (needs_runtime) {
#if defined(_WIN32)
        std::vector<wchar_t> path(32768);
        const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (count == 0 || count >= path.size()) {
            cleanup_objects();
            std::cerr << "xc: cannot locate the Win64 exception runtime\n";
            return 5;
        }
        const auto runtime = std::filesystem::path(path.data()).parent_path() / "x_win64_personality.lib";
        request.archive_paths.push_back(runtime.string());
        request.libraries = {"kernel32", "ntdll"};
        request.disable_default_libraries = false;
        request.entry_symbol = "mainCRTStartup";
#else
        cleanup_objects();
        std::cerr << "xc: native exception programs require the Win64 runtime\n";
        return 5;
#endif
    }

    const auto plan = xfrontend::create_system_linker_plan(request);
    if (!plan.succeeded()) {
        for (const auto& diagnostic : plan.diagnostics) report(options.inputs.front(), diagnostic);
        cleanup_objects();
        return 5;
    }

    std::vector<std::string> storage;
    storage.reserve(plan.arguments.size() + 1);
    storage.push_back(plan.executable);
    for (const auto& argument : plan.arguments) storage.push_back(argument);
    if (needs_runtime) storage.push_back("/alternatename:__x_eh_main=" + entry);
#if defined(_WIN32)
    for (auto& value : storage)
        value = xfrontend::quote_system_linker_argument(request.kind, value);
#endif

    std::vector<char*> args;
    args.reserve(storage.size() + 1);
    for (auto& value : storage) args.push_back(const_cast<char*>(value.c_str()));
    args.push_back(nullptr);

#if defined(_WIN32)
    const int status = static_cast<int>(XC_SPAWN(_P_WAIT, plan.executable.c_str(), args.data()));
#else
    int status = 0;
    pid_t pid = 0;
    const int spawn_result = posix_spawnp(&pid, storage.front().c_str(), nullptr, nullptr,
                                          args.data(), environ);
    if (spawn_result == 0) {
        int wait_status = 0;
        if (waitpid(pid, &wait_status, 0) < 0) status = 1;
        else status = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) : 1;
    } else {
        status = spawn_result;
    }
#endif

    cleanup_objects();

    if (status != 0) {
        std::cerr << "xc: error XC0005: linker '" << plan.executable
                  << "' failed or was not found (status " << status << ")\n"
                  << "      run inside a Visual Studio x64 developer prompt, or pass --linker <path>\n";
        return 6;
    }

    std::cout << "xc: wrote " << output.string() << '\n';
    return 0;
}
