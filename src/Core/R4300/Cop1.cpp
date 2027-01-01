/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>

#include <R4300/Cop1Helpers.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace Core::R4300
{
namespace
{
// The operands of the current instruction.
template <typename T> T &source()
{
    return fpr<T>(cffs());
}

template <typename T> T &target()
{
    return fpr<T>(cfft());
}

template <typename T> T &destination()
{
    return fpr<T>(cffd());
}

// The operations take the operands by value. That keeps their order in the compiled code, which decides whose payload a
// NaN result has.
constexpr auto add = [](auto a, auto b) { return a + b; };
constexpr auto subtract = [](auto a, auto b) { return a - b; };
constexpr auto multiply = [](auto a, auto b) { return a * b; };
constexpr auto divide = [](auto a, auto b) { return a / b; };

// ADD, SUB, MUL and DIV.
template <typename Float, auto Compute> void arithmetic()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(source<Float>())) return;
    if (reject_float_input(target<Float>())) return;
    destination<Float>() = Compute(source<Float>(), target<Float>());
    if (reject_float_output(destination<Float>())) return;
    g_state.PC++;
}

template <typename Float> void square_root()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(source<Float>())) return;
    destination<Float>() = sqrt(source<Float>());
    if (reject_float_output(destination<Float>())) return;
    g_state.PC++;
}

// ABS and NEG can't fail. They have to call fabs and negate directly on the register, so that signaling NaNs keep their
// bits.
template <typename Float> void absolute()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(source<Float>())) return;
    destination<Float>() = fabs(source<Float>());
    g_state.PC++;
}

template <typename Float> void negate()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(source<Float>())) return;
    destination<Float>() = -source<Float>();
    g_state.PC++;
}

// MOV isn't an arithmetic instruction, so it needs no checks.
template <typename Float> void move()
{
    if (check_cop1_unusable()) return;
    destination<Float>() = source<Float>();
    g_state.PC++;
}

// The conversions to integers. Words are written to the single view and longs to the double view.
template <typename Float, typename Integer, int Mode = use_current_rounding> void to_integer()
{
    using Destination = std::conditional_t<sizeof(Integer) == sizeof(float), float, double>;
    if (check_cop1_unusable()) return;
    if (reject_float_input(source<Float>())) return;
    convert_to_integer<Integer, Mode>(&source<Float>(), &destination<Destination>());
    // COMPAT: The conversions from doubles don't check whether they failed.
    if constexpr (std::is_same_v<Float, float>)
        if (reject_float_conversion()) return;
    g_state.PC++;
}

template <typename Integer, typename Float> void from_integer()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    destination<Float>() = source<Integer>();
    g_state.PC++;
}

// The C.cond instructions.
template <typename Float, uint32_t Condition, bool CheckUsable = true> void compare()
{
    if constexpr (CheckUsable)
        if (check_cop1_unusable()) return;
    const auto result = compare_floats(Condition, source<Float>(), target<Float>());
    if (!result) return;
    set_cop1_condition(*result);
    g_state.PC++;
}
} // namespace

void MFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        rrt32() = *((int32_t *)g_state.reg_cop1_simple[rfs()]);
        sign_extended(rrt());
    }
    g_state.PC++;
}

void DMFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg) rrt() = *((int64_t *)g_state.reg_cop1_double[rfs()]);
    g_state.PC++;
}

void CFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        if (rfs() == 31)
        {
            rrt32() = g_state.FCR31;
            sign_extended(rrt());
        }
        if (rfs() == 0)
        {
            rrt32() = g_state.FCR0;
            sign_extended(rrt());
        }
    }
    g_state.PC++;
}

void MTC1()
{
    if (check_cop1_unusable()) return;
    *((int32_t *)g_state.reg_cop1_simple[rfs()]) = rrt32();
    g_state.PC++;
}

void DMTC1()
{
    if (check_cop1_unusable()) return;
    *((int64_t *)g_state.reg_cop1_double[rfs()]) = rrt();
    g_state.PC++;
}

void CTC1()
{
    if (check_cop1_unusable()) return;
    if (rfs() == 31) g_state.FCR31 = rrt32() & fcr31_write_mask;
    g_state.rounding_mode = fcr31_rounding_mode(g_state.FCR31);
    set_rounding();
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    if (rfs() == 31 && check_fcr31_exception()) return;
    g_state.PC++;
}

void CVT_S_L()
{
    from_integer<int64_t, float>();
}

void CVT_D_L()
{
    from_integer<int64_t, double>();
}

void CVT_S_W()
{
    from_integer<int32_t, float>();
}

void CVT_D_W()
{
    from_integer<int32_t, double>();
}

void ADD_S()
{
    arithmetic<float, add>();
}

void SUB_S()
{
    arithmetic<float, subtract>();
}

void MUL_S()
{
    arithmetic<float, multiply>();
}

void DIV_S()
{
    arithmetic<float, divide>();
}

void SQRT_S()
{
    square_root<float>();
}

void ABS_S()
{
    absolute<float>();
}

void MOV_S()
{
    move<float>();
}

void NEG_S()
{
    negate<float>();
}

void ROUND_L_S()
{
    to_integer<float, int64_t, MUP_ROUND_NEAREST>();
}

void TRUNC_L_S()
{
    to_integer<float, int64_t, MUP_ROUND_TRUNC>();
}

void CEIL_L_S()
{
    to_integer<float, int64_t, MUP_ROUND_CEIL>();
}

void FLOOR_L_S()
{
    to_integer<float, int64_t, MUP_ROUND_FLOOR>();
}

void ROUND_W_S()
{
    to_integer<float, int32_t, MUP_ROUND_NEAREST>();
}

void TRUNC_W_S()
{
    to_integer<float, int32_t, MUP_ROUND_TRUNC>();
}

void CEIL_W_S()
{
    to_integer<float, int32_t, MUP_ROUND_CEIL>();
}

void FLOOR_W_S()
{
    to_integer<float, int32_t, MUP_ROUND_FLOOR>();
}

void CVT_D_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_simple[cffs()];
    g_state.PC++;
}

void CVT_W_S()
{
    to_integer<float, int32_t>();
}

void CVT_L_S()
{
    to_integer<float, int64_t>();
}

void C_F_S()
{
    compare<float, 0>();
}

void C_UN_S()
{
    compare<float, compare_unordered>();
}

void C_EQ_S()
{
    if (check_cop1_unusable()) return;
    const float a = source<float>(), b = target<float>();
    // COMPAT: The dynarec interprets some instructions, such as the first one of a block that hasn't been compiled yet.
    // Those have always compared NaNs accurately, even though its compiled code didn't. Following the setting there
    // could desync movies that were recorded with the legacy behaviour.
    set_cop1_condition(std::isnan(a) || std::isnan(b) ? !g_state.dynacore && !is_ceqs_accurate() : a == b);
    g_state.PC++;
}

void C_UEQ_S()
{
    compare<float, compare_unordered | compare_equal>();
}

void C_OLT_S()
{
    compare<float, compare_less>();
}

void C_ULT_S()
{
    compare<float, compare_unordered | compare_less>();
}

void C_OLE_S()
{
    compare<float, compare_equal | compare_less>();
}

void C_ULE_S()
{
    compare<float, compare_unordered | compare_equal | compare_less>();
}

void C_SF_S()
{
    compare<float, compare_signaling>();
}

void C_NGLE_S()
{
    compare<float, compare_signaling | compare_unordered>();
}

void C_SEQ_S()
{
    compare<float, compare_signaling | compare_equal>();
}

void C_NGL_S()
{
    compare<float, compare_signaling | compare_unordered | compare_equal>();
}

void C_LT_S()
{
    compare<float, compare_signaling | compare_less>();
}

void C_NGE_S()
{
    compare<float, compare_signaling | compare_unordered | compare_less>();
}

void C_LE_S()
{
    compare<float, compare_signaling | compare_equal | compare_less>();
}

void C_NGT_S()
{
    compare<float, compare_signaling | compare_unordered | compare_equal | compare_less>();
}

// Double-precision operations

void ADD_D()
{
    arithmetic<double, add>();
}

void SUB_D()
{
    arithmetic<double, subtract>();
}

void MUL_D()
{
    arithmetic<double, multiply>();
}

void DIV_D()
{
    arithmetic<double, divide>();
}

void SQRT_D()
{
    square_root<double>();
}

void ABS_D()
{
    absolute<double>();
}

void MOV_D()
{
    move<double>();
}

void NEG_D()
{
    negate<double>();
}

void ROUND_L_D()
{
    to_integer<double, int64_t, MUP_ROUND_NEAREST>();
}

void TRUNC_L_D()
{
    to_integer<double, int64_t, MUP_ROUND_TRUNC>();
}

void CEIL_L_D()
{
    to_integer<double, int64_t, MUP_ROUND_CEIL>();
}

void FLOOR_L_D()
{
    to_integer<double, int64_t, MUP_ROUND_FLOOR>();
}

void ROUND_W_D()
{
    to_integer<double, int32_t, MUP_ROUND_NEAREST>();
}

void TRUNC_W_D()
{
    to_integer<double, int32_t, MUP_ROUND_TRUNC>();
}

void CEIL_W_D()
{
    to_integer<double, int32_t, MUP_ROUND_CEIL>();
}

void FLOOR_W_D()
{
    to_integer<double, int32_t, MUP_ROUND_FLOOR>();
}

void CVT_S_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (get_sync_config().wii_vc_emulation)
    {
        set_rounding(MUP_ROUND_TRUNC);
    }
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_double[cffs()];
    if (get_sync_config().wii_vc_emulation)
    {
        set_rounding();
    }
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void CVT_W_D()
{
    to_integer<double, int32_t>();
}

void CVT_L_D()
{
    to_integer<double, int64_t>();
}

void C_F_D()
{
    compare<double, 0>();
}

void C_UN_D()
{
    compare<double, compare_unordered>();
}

void C_EQ_D()
{
    compare<double, compare_equal>();
}

void C_UEQ_D()
{
    compare<double, compare_unordered | compare_equal>();
}

void C_OLT_D()
{
    compare<double, compare_less>();
}

void C_ULT_D()
{
    compare<double, compare_unordered | compare_less>();
}

void C_OLE_D()
{
    compare<double, compare_equal | compare_less>();
}

void C_ULE_D()
{
    compare<double, compare_unordered | compare_equal | compare_less>();
}

// COMPAT: C.SF.D, C.NGLE.D, C.SEQ.D and C.NGL.D don't check that COP1 is usable.
void C_SF_D()
{
    compare<double, compare_signaling, false>();
}

void C_NGLE_D()
{
    compare<double, compare_signaling | compare_unordered, false>();
}

void C_SEQ_D()
{
    compare<double, compare_signaling | compare_equal, false>();
}

void C_NGL_D()
{
    compare<double, compare_signaling | compare_unordered | compare_equal, false>();
}

void C_LT_D()
{
    compare<double, compare_signaling | compare_less>();
}

void C_NGE_D()
{
    compare<double, compare_signaling | compare_unordered | compare_less>();
}

void C_LE_D()
{
    compare<double, compare_signaling | compare_equal | compare_less>();
}

void C_NGT_D()
{
    compare<double, compare_signaling | compare_unordered | compare_equal | compare_less>();
}
} // namespace Core::R4300
