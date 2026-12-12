// SPDX-FileCopyrightText: 2026 Hector Moradi
// SPDX-License-Identifier: GPL-3.0-or-later
#include "xfrontend/target_abi.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace xfrontend;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void test_scalar_layouts_across_target_abis() {
    const std::vector<TargetAbiDescriptor> targets{
        make_sysv_amd64_target(), make_win64_target(), make_aapcs64_target()};
    for (const auto& target : targets) {
        const auto i8 = make_builtin_scalar_abi_layout("int8", target);
        const auto u16 = make_builtin_scalar_abi_layout("uint16", target);
        const auto i32 = make_builtin_scalar_abi_layout("int32", target);
        const auto u64 = make_builtin_scalar_abi_layout("uint64", target);
        const auto f32 = make_builtin_scalar_abi_layout("float", target);
        const auto f64 = make_builtin_scalar_abi_layout("double", target);
        const auto boolean = make_builtin_scalar_abi_layout("bool", target);
        const auto character = make_builtin_scalar_abi_layout("char", target);
        const auto isize = make_builtin_scalar_abi_layout("isize", target);
        const auto usize = make_builtin_scalar_abi_layout("usize", target);
        require(i8 && i8->size == 1U && i8->alignment == 1U, "int8 physical layout mismatch");
        require(u16 && u16->size == 2U && u16->alignment == 2U, "uint16 physical layout mismatch");
        require(i32 && i32->size == 4U && i32->alignment == 4U, "int32 physical layout mismatch");
        require(u64 && u64->size == 8U && u64->alignment == 8U, "uint64 physical layout mismatch");
        require(f32 && f32->kind == AbiTypeKind::Floating && f32->size == 4U,
                "float32 physical layout mismatch");
        require(f64 && f64->kind == AbiTypeKind::Floating && f64->size == 8U,
                "float64 physical layout mismatch");
        require(boolean && boolean->size == 1U, "bool must have one-byte layout");
        require(character && character->size == 4U, "char must have 32-bit scalar layout");
        require(isize && usize && isize->size == target.pointer_size &&
                    usize->size == target.pointer_size,
                "size types must follow target pointer width");
    }
}

void test_aliases_share_canonical_abi_layout() {
    const auto target = make_sysv_amd64_target();
    const auto int_layout = make_builtin_scalar_abi_layout("int", target);
    const auto int32_layout = make_builtin_scalar_abi_layout("int32", target);
    const auto integer_layout = make_builtin_scalar_abi_layout("integer", target);
    const auto uint_layout = make_builtin_scalar_abi_layout("uint", target);
    const auto uint32_layout = make_builtin_scalar_abi_layout("uint32", target);
    require(int_layout && int32_layout && integer_layout, "int aliases should resolve to layouts");
    require(int_layout->type_name == "int32" && int32_layout->type_name == "int32" &&
                integer_layout->type_name == "int32",
            "int/int32/integer must share canonical ABI identity");
    require(uint_layout && uint32_layout && uint_layout->type_name == uint32_layout->type_name,
            "uint alias must share uint32 ABI identity");
    require(!make_builtin_scalar_abi_layout("long", target),
            "legacy long must not silently enter the core builtin type set");
    require(!make_builtin_scalar_abi_layout("string", target),
            "managed string has no direct scalar ABI layout");
}

void test_scalar_layouts_feed_argument_classifier() {
    const auto target = make_sysv_amd64_target();
    const auto integer = make_builtin_scalar_abi_layout("int32", target);
    const auto floating = make_builtin_scalar_abi_layout("float", target);
    require(integer && floating, "expected canonical scalar layouts");
    TargetAbiCallRequest request;
    request.symbol_id = "numeric-abi-smoke";
    request.linkage_name = "numeric_abi_smoke";
    request.arguments.push_back({integer->type_name});
    request.arguments.push_back({floating->type_name});
    std::vector<AbiTypeLayout> layouts{*integer, *floating};
    const auto plan = classify_target_abi_call(target, layouts, request);
    require(plan.arguments.size() == 2U, "classifier should place both scalar arguments");
    require(plan.arguments[0].physical_type_kind == AbiTypeKind::Integer,
            "integer parameter must use integer ABI class");
    require(plan.arguments[1].physical_type_kind == AbiTypeKind::Floating,
            "float32 parameter must use floating ABI class");
    require(plan.arguments[0].locations.front().kind == TargetLocationKind::GeneralPurposeRegister,
            "integer scalar should use a general-purpose register");
    require(plan.arguments[1].locations.front().kind == TargetLocationKind::FloatingPointRegister,
            "floating scalar should use a floating-point register");
}

void test_scalar_argument_classification_for_win64_and_aapcs64() {
    const std::vector<TargetAbiDescriptor> targets{make_win64_target(), make_aapcs64_target()};
    for (const auto& target : targets) {
        const auto integer = make_builtin_scalar_abi_layout("int32", target);
        const auto floating = make_builtin_scalar_abi_layout("float", target);
        require(integer && floating, "supported target must provide scalar ABI layouts");
        TargetAbiCallRequest request;
        request.symbol_id = "numeric-abi-cross-target";
        request.linkage_name = "numeric_abi_cross_target";
        request.arguments.push_back({integer->type_name});
        request.arguments.push_back({floating->type_name});
        const std::vector<AbiTypeLayout> layouts{*integer, *floating};
        const auto plan = classify_target_abi_call(target, layouts, request);
        require(plan.arguments.size() == 2U, "target classifier must place both scalar arguments");
        require(plan.arguments[0].locations.size() == 1U &&
                    plan.arguments[0].locations.front().kind == TargetLocationKind::GeneralPurposeRegister,
                "integer scalar must use the target general-purpose argument class");
        require(plan.arguments[1].locations.size() == 1U &&
                    plan.arguments[1].locations.front().kind == TargetLocationKind::FloatingPointRegister,
                "float scalar must use the target floating-point argument class");
        if (target.kind == TargetAbiKind::Win64) {
            require(plan.shadow_space_size == 32U,
                    "Win64 scalar call plan must reserve the 32-byte shadow space");
            require(plan.arguments[0].locations.front().register_index == 0U &&
                        plan.arguments[1].locations.front().register_index == 1U,
                    "Win64 mixed scalar arguments must follow positional register slots");
        } else {
            require(plan.shadow_space_size == 0U,
                    "AAPCS64 call plan must not reserve Win64 shadow space");
            require(plan.arguments[0].locations.front().register_index == 0U &&
                        plan.arguments[1].locations.front().register_index == 0U,
                    "AAPCS64 must allocate integer and floating arguments in independent register banks");
        }
    }
}

} // namespace

int main() {
    try {
        test_scalar_layouts_across_target_abis();
        test_aliases_share_canonical_abi_layout();
        test_scalar_layouts_feed_argument_classifier();
        test_scalar_argument_classification_for_win64_and_aapcs64();
        std::cout << "Numeric ABI: 4 passed, 0 failed, 4 executed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Numeric ABI FAIL: " << error.what() << '\n';
        return 1;
    }
}
