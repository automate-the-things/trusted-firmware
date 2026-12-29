#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-ns-needs.py (make scripts-test).

Each test writes a TF-M checkout in the form the pinned source has, changes one
statement of it and runs the real script on it.
"""

import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-ns-needs.py")
PLATFORM = "stm/stm32h573i_dk"

PINS = ["pa1", "pa2", "pa7", "pc1", "pc4", "pc5", "pg11", "pg12", "pg13"]
GRANTED = (["eth"] + PINS + ["gpioa-clk", "gpioc-clk", "gpiog-clk"]
           + ["eth-clk", "sbs-pmcr", "ns-data"])

BL2 = "bl2/low_level_security.c"
TARGET = "secure/target_cfg.c"
ISOLATION = "secure/tfm_hal_isolation.c"
SYSTEM = "Device/Source/Templates/system_stm32h5xx.c"
SPE_SYSTEM = "secure/system_stm32h5xx.c"
VENDOR_HAL = "hal/Src/stm32h5xx_hal_rcc.c"

# PLL1 on the HSI: 64 MHz / 8 x 60 / 2. ST's source takes the 8 from the name
# of the field's position.
SET_SYS_CLOCK = """\
static void SetSysClock(void)
{
  MODIFY_REG(RCC->HSICFGR, RCC_HSICFGR_HSITRIM, 0x40 << RCC_HSICFGR_HSITRIM_Pos);
  MODIFY_REG(RCC->CR, RCC_CR_HSIDIV, RCC_HSI_DIV1);
  SET_BIT(RCC->CR, RCC_CR_HSION);
  while((RCC->CR & RCC_CR_HSIRDY) != RCC_CR_HSIRDY)
  {
  }
  MODIFY_REG(FLASH->ACR, FLASH_ACR_LATENCY, FLASH_ACR_LATENCY_5WS);
  MODIFY_REG(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1SRC, RCC_PLL1CFGR_PLL1SRC_0);
  SET_BIT(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1PEN);
  SET_BIT(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1QEN);
  SET_BIT(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1REN);
  CLEAR_BIT(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1FRACEN);
  MODIFY_REG(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1RGE, RCC_PLL1CFGR_PLL1SRC_1 << RCC_PLL1CFGR_PLL1RGE_Pos);
  MODIFY_REG(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1VCOSEL, RCC_PLL1VCOWIDE << RCC_PLL1CFGR_PLL1VCOSEL_Pos);
  MODIFY_REG(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1M, RCC_PLL1CFGR_PLL1M_Pos  << RCC_PLL1CFGR_PLL1M_Pos);
  MODIFY_REG(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1N, (60U - 1UL) << RCC_PLL1DIVR_PLL1N_Pos);
  MODIFY_REG(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1P, (2U - 1UL) << RCC_PLL1DIVR_PLL1P_Pos);
  MODIFY_REG(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1Q, (2U - 1UL) << RCC_PLL1DIVR_PLL1Q_Pos);
  MODIFY_REG(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1R, (2U - 1UL) << RCC_PLL1DIVR_PLL1R_Pos);
  SET_BIT(RCC->CR, RCC_CR_PLL1ON);
  MODIFY_REG(RCC->CFGR2, RCC_CFGR2_HPRE, RCC_SYSCLK_DIV1);
  MODIFY_REG(RCC->CFGR2, RCC_CFGR2_PPRE1, RCC_HCLK_DIV1);
  MODIFY_REG(RCC->CFGR2, RCC_CFGR2_PPRE2, RCC_HCLK_DIV1);
  MODIFY_REG(RCC->CFGR2, RCC_CFGR2_PPRE3, RCC_HCLK_DIV1);
  MODIFY_REG(RCC->CFGR1, RCC_CFGR1_SW, (RCC_CFGR1_SW_1 | RCC_CFGR1_SW_0));
  while((RCC->CFGR1 & RCC_CFGR1_SWS) != (RCC_CFGR1_SWS_1 | RCC_CFGR1_SWS_0))
  {
  }
  RCC->CR |= RCC_CR_HSI48ON;
}
"""
CLOCK_UPDATE = """\
void SystemCoreClockUpdate(void)
{
  hsivalue = (uint32_t)(HSI_VALUE >> ((RCC->CR & RCC_CR_HSIDIV)>> 3));
  plln = (uint32_t)(RCC->PLL1DIVR & RCC_PLL1DIVR_PLL1N) + 1U;
}
"""

SOURCES = {
    BL2: """\
static void gtzc_init_cfg(void);

void LL_SECU_ApplyRunTimeProtections(void)
{
  /* Configure NonSecure memory */
  gtzc_init_cfg();
}

static void  gtzc_init_cfg(void)
{
  /* configuration stage */
  if (uFlowStage == FLOW_STAGE_CFG)
  {
    __HAL_RCC_GTZC1_CLK_ENABLE();
    GTZC_TZSC1_S->SECCFGR3 = GTZC_CFGR3_SAES_Msk;
  }
  else
  {
    /* nothing to do */
  }
}

#if defined(MCUBOOT_EXT_LOADER)
static void gtzc_loader_cfg(void)
{
    GTZC_TZSC1_S->SECCFGR3 = ~TZSC_MASK_R3;
    GPIOA_S->SECCFGR = ~GPIOA_MASK_SECCFG;
}
#endif
""",
    TARGET: """\
#define PERIPHERALS_BASE_NS_START (PERIPH_BASE_NS)
#define PERIPHERALS_BASE_NS_END   (0x4FFFFFFF)
#define FLAG_NPRIV (1)
#define FLAG_NSEC (1<<1)
#define TFM_NS_REGION_DATA_1 1
#define TFM_NS_REGION_PERIPH_1 4

const struct sau_cfg_t sau_init_cfg[] = {
    {
        TFM_NS_REGION_DATA_1,
        SRAM1_BASE_NS,
        (SRAM1_BASE_NS + _SRAM1_SIZE_MAX - 1),
        TFM_FALSE,
#ifdef FLOW_CONTROL
        FLOW_STEP_SAU_EN_R1,
#endif /* FLOW_CONTROL */
    },
    /* Configure the peripherals space */
    {
        TFM_NS_REGION_PERIPH_1,
        PERIPHERALS_BASE_NS_START,
        PERIPHERALS_BASE_NS_END,
        TFM_FALSE,
    },
};

/*  set all pin mux to un-secure */
void pinmux_init_cfg(void)
{
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  GPIOA_S->SECCFGR = 0x0;
  GPIOC_S->SECCFGR = 0x0;
  GPIOG_S->SECCFGR = 0x0;
}

void gtzc_init_cfg(void)
{
  if (uFlowStage == FLOW_STAGE_CFG)
  {
    gtzc_config_sram(SRAM1_BASE, SRAM1_SIZE, (NS_DATA_START - NS_RAM_ALIAS(0)),
            (NS_DATA_START + NS_DATA_SIZE - 1) - NS_RAM_ALIAS(0), FLAG_NSEC | FLAG_NPRIV);
    HAL_GTZC_TZSC_ConfigPeriphAttributes(GTZC_PERIPH_RNG, GTZC_TZSC_PERIPH_SEC | GTZC_TZSC_PERIPH_PRIV);
#if (defined (MBEDTLS_SHA256_C) && defined (MBEDTLS_SHA256_ALT)) \\
 || (defined (MBEDTLS_SHA1_C) && defined (MBEDTLS_SHA1_ALT))
    HAL_GTZC_TZSC_ConfigPeriphAttributes(GTZC_PERIPH_HASH, GTZC_TZSC_PERIPH_SEC | GTZC_TZSC_PERIPH_PRIV);
#endif
  }
}
""",
    ISOLATION: """\
#if !defined(BL2)
""" + SET_SYS_CLOCK + """\
#endif
FIH_RET_TYPE(enum tfm_hal_status_t) tfm_hal_set_up_static_boundaries(
                                            uintptr_t *p_spm_boundary)
{
    gtzc_init_cfg();
    sau_and_idau_cfg();
    pinmux_init_cfg();
    FIH_RET(fih_int_encode(TFM_HAL_SUCCESS));
}
""",
    # The comment is ST's and is wrong.
    SYSTEM: """\
static void SetSysClock(void);

void SystemInit(void)
{
  #if (__FPU_PRESENT == 1) && (__FPU_USED == 1)
   SCB->CPACR |= ((3UL << 20U)|(3UL << 22U));
  #endif
  /* Flash settings for System clock 250 MHz */
  SetSysClock();
}
""" + CLOCK_UPDATE + SET_SYS_CLOCK,
    SPE_SYSTEM: """\
void SystemInit(void)
{
  SCB->VTOR = 0;
}
""" + CLOCK_UPDATE,
    VENDOR_HAL: """\
HAL_StatusTypeDef HAL_RCC_DeInit(void)
{
  WRITE_REG(RCC->CR, RCC_CR_HSION);
}
""",
}

RNG_SECURE = ("GTZC_PERIPH_RNG, "
              "GTZC_TZSC_PERIPH_SEC | GTZC_TZSC_PERIPH_PRIV")
RNG_CALL = "HAL_GTZC_TZSC_ConfigPeriphAttributes(%s);" % RNG_SECURE
BL2_WRITE = "GTZC_TZSC1_S->SECCFGR3 = GTZC_CFGR3_SAES_Msk;"
PORT_A = "  GPIOA_S->SECCFGR = 0x0;\n"
SRAM_CALL = "    gtzc_config_sram(SRAM1_BASE"


class NsNeeds(unittest.TestCase):

    def run_script(self, needs, *changes, platform=PLATFORM):
        """The script's run on the tree with each (file, old, new) made."""
        sources = dict(SOURCES)
        for name, old, new in changes:
            self.assertEqual(sources[name].count(old), 1, old)
            sources[name] = sources[name].replace(old, new)
        with tempfile.TemporaryDirectory() as work:
            target = os.path.join(work, "tf-m", "platform", "ext", "target")
            os.makedirs(os.path.join(target, "stm", "stm32h573i_dk"))
            for name, text in sources.items():
                path = os.path.join(target, "stm/common/stm32h5xx", name)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            return subprocess.run(
                [sys.executable, "-B", SCRIPT, platform, work, *needs],
                capture_output=True, text=True, timeout=60, check=False)

    def assert_refused(self, need, why, *changes, after=()):
        """`need` stops the script by name, with nothing on stdout."""
        got = self.run_script([*after, need], *changes)
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn("tfm-ns-needs.py: %s: " % need, got.stderr)
        self.assertIn(why, got.stderr)
        self.assertEqual(got.stdout, "")

    def test_every_need_granted_prints_its_line(self):
        got = self.run_script(GRANTED)
        self.assertEqual(got.returncode, 0, got.stderr)
        self.assertEqual(got.stdout, "".join("%s=ns\n" % n for n in GRANTED))

        rng_ns = (TARGET, RNG_SECURE, "GTZC_PERIPH_RNG, GTZC_TZSC_PERIPH_NSEC")
        got = self.run_script(["rng"], rng_ns)
        self.assertEqual((got.returncode, got.stdout), (0, "rng=ns\n"),
                         got.stderr)

    def test_a_need_the_secure_side_keeps_is_refused_by_name(self):
        kept = "the Secure side keeps it"
        eth_bl2 = (BL2, BL2_WRITE, "GTZC_TZSC1_S->SECCFGR3 = "
                   "GTZC_CFGR3_SAES_Msk | GTZC_CFGR3_ETHERNET_Msk;")
        eth_spe = (TARGET, "GTZC_PERIPH_RNG,", "GTZC_PERIPH_ETHERNET,")
        cases = [
            ("rng", ()),
            ("eth", (eth_bl2,)),
            ("eth", (eth_spe,)),
            ("eth-clk", (eth_spe,)),
            ("sbs-pmcr", (eth_spe,)),
            ("pa7", ((TARGET, PORT_A, PORT_A.replace("0x0", "0x80")),)),
            ("gpioa-clk", ((TARGET, PORT_A, PORT_A.replace("0x0", "0x80")),)),
            ("ns-data", ((TARGET, "FLAG_NSEC | FLAG_NPRIV", "FLAG_NPRIV"),)),
        ]
        for need, changes in cases:
            with self.subTest(need=need, changes=changes):
                # pc1 is granted in each of these trees, and not printed.
                self.assert_refused(need, kept, *changes, after=["pc1"])

        with self.subTest("a pin of the same port that is not kept"):
            got = self.run_script(
                ["pa1"], (TARGET, PORT_A, PORT_A.replace("0x0", "0x80")))
            self.assertEqual(got.stdout, "pa1=ns\n", got.stderr)

    def test_a_form_it_does_not_know_is_refused(self):
        eth_call = RNG_CALL.replace("RNG", "ETHERNET")
        helper = "void other(void)\n{\n  %s\n}\nvoid pinmux_init_cfg(void)"
        pinmux = "void pinmux_init_cfg(void)"
        cases = {
            "BL2 leaves the register alone": ("eth", (BL2, BL2_WRITE, "")),
            "BL2 sets bits in it": (
                "eth", (BL2, BL2_WRITE, BL2_WRITE.replace(" = ", " |= "))),
            "BL2 writes a number": (
                "eth", (BL2, "GTZC_CFGR3_SAES_Msk", "0x800")),
            "BL2 writes it under a condition": (
                "eth", (BL2, BL2_WRITE, "#ifdef X\n%s\n#endif" % BL2_WRITE)),
            "BL2 does not call its writer": (
                "eth", (BL2, "  gtzc_init_cfg();\n", "")),
            "BL2 may leave before it calls its writer": (
                "eth", (BL2, "  gtzc_init_cfg();\n",
                        "  if (x) { return; }\n  gtzc_init_cfg();\n")),
            "the secure image may leave before the call": (
                "pa1", (ISOLATION, "    pinmux_init_cfg();\n",
                        "    if (x) FIH_RET(e);\n    pinmux_init_cfg();\n")),
            "the pin's register may be jumped over": (
                "pa1", (TARGET, PORT_A, "  if (x) goto out;\n" + PORT_A)),
            "the attributes come from a variable": (
                "rng", (TARGET, RNG_SECURE, "GTZC_PERIPH_RNG, att")),
            "the peripheral comes from a variable": (
                "eth", (TARGET, RNG_SECURE, RNG_SECURE.replace(
                    "GTZC_PERIPH_RNG", "periph"))),
            "every peripheral at once": (
                "eth", (TARGET, "GTZC_PERIPH_RNG", "GTZC_PERIPH_ALL")),
            "kept only under a preprocessor condition": (
                "eth", (TARGET, "GTZC_PERIPH_HASH", "GTZC_PERIPH_ETHERNET")),
            "kept only under a run-time condition": (
                "eth", (TARGET, RNG_CALL, "if (x) { %s }" % eth_call)),
            "kept in another function": (
                "eth", (TARGET, pinmux, helper % eth_call)),
            "the pin's register is not written": ("pa1", (TARGET, PORT_A, "")),
            "the pin's register takes a macro": (
                "pa1", (TARGET, PORT_A, PORT_A.replace("0x0", "PORT_A_SEC"))),
            "the pin's register is written twice": (
                "pa1", (TARGET, PORT_A, PORT_A * 2)),
            "the pin's register is written elsewhere": (
                "pa1", (TARGET, pinmux, helper % "GPIOA->SECCFGR = 0x2;")),
            "the port's clock is off at the write": (
                "pa1", (TARGET, "  __HAL_RCC_GPIOA_CLK_ENABLE();\n", "")),
            "the port's clock is turned off again before the write": (
                "pa1", (TARGET, PORT_A,
                        "  __HAL_RCC_GPIOA_CLK_DISABLE();\n" + PORT_A)),
            "the port's clock may be turned off again before the write": (
                "pa1", (TARGET, PORT_A,
                        "  if (x) __HAL_RCC_GPIOA_CLK_DISABLE();\n" + PORT_A)),
            "the port's clock enable is defined away": (
                "pa1", (TARGET, pinmux,
                        "#define __HAL_RCC_GPIOA_CLK_ENABLE()\n" + pinmux)),
            "a macro writes the pin's register": (
                "pa1", (TARGET, pinmux,
                        "#define LOCK_A() \\\n  GPIOA_S->SECCFGR = 0x2\n"
                        + pinmux)),
            "the pin goes through the HAL": (
                "pa1", (TARGET, pinmux, helper % (
                    "HAL_GPIO_ConfigPinAttributes(p, n, GPIO_PIN_SEC);"))),
            "pinmux_init_cfg is not called": (
                "pa1", (ISOLATION, "    pinmux_init_cfg();\n", "")),
            "the SBS is given a secure function": (
                "sbs-pmcr", (TARGET, pinmux, helper % "SBS->SECCFGR = 1;")),
            "the data region is not opened": (
                "ns-data", (TARGET, "(NS_DATA_START - ", "(S_DATA_START - ")),
            "the data region is opened under a condition": (
                "ns-data", (TARGET, SRAM_CALL, "    if (x)\n" + SRAM_CALL)),
            "the SAU leaves the SRAM Secure": (
                "ns-data", (TARGET, "        SRAM1_BASE_NS,\n", "")),
            "the SAU leaves the peripherals Secure": (
                "eth", (TARGET, "        PERIPHERALS_BASE_NS_START,\n", "")),
            "the SAU's peripheral region ends before the MAC": (
                "eth", (TARGET, "(0x4FFFFFFF)", "(0x40017FFF)")),
        }
        for form, (need, change) in cases.items():
            with self.subTest(form):
                self.assert_refused(need, "not a form this script knows",
                                    change)

    def test_the_clock_bl2_leaves_is_read_from_its_source(self):
        def line(field):
            """The one line of SetSysClock that writes `field`."""
            found = [text for text in SET_SYS_CLOCK.splitlines(keepends=True)
                     if ", %s" % field in text and "while" not in text]
            self.assertEqual(len(found), 1, field)
            return found[0]

        m, n, p = (line("RCC_PLL1CFGR_PLL1M,"), line("RCC_PLL1DIVR_PLL1N,"),
                   line("RCC_PLL1DIVR_PLL1P,"))
        hsi, hpre = line("RCC_CR_HSIDIV,"), line("RCC_CFGR2_HPRE,")
        granted = {
            240000000: (),
            250000000: ((SYSTEM, m, m.replace("PLL1M_Pos  <<", "PLL1M_Pos <<")
                         .replace("RCC_PLL1CFGR_PLL1M_Pos <<", "16U <<")),
                        (SYSTEM, "(60U ", "(125U ")),
            160000000: ((SYSTEM, "(60U ", "(40U "),),
            120000000: ((SYSTEM, p, p.replace("(2U", "(4U")),),
            60000000: ((SYSTEM, hpre, hpre.replace("DIV1", "DIV4")),),
            30000000: ((SYSTEM, hsi, hsi.replace("DIV1", "DIV8")),),
        }
        for hz, changes in granted.items():
            with self.subTest(hz):
                got = self.run_script(["hclk=%d" % hz], *changes)
                self.assertEqual((got.returncode, got.stdout),
                                 (0, "hclk=%d\n" % hz), got.stderr)

        # The comment's clock, and one a rounded answer would grant.
        self.assert_refused("hclk=250000000", "at 240000000 Hz")
        self.assert_refused("hclk=213333333", "at 213333333 Hz",
                            (SYSTEM, m, m.replace("PLL1M_Pos  <<", "PLL1M_Pos <<")
                             .replace("RCC_PLL1CFGR_PLL1M_Pos <<", "9U <<")))

        write = "  MODIFY_REG(RCC->CFGR2, RCC_CFGR2_HPRE, RCC_SYSCLK_DIV2);\n"
        call = "  SetSysClock();\n"
        vtor = "  SCB->VTOR = 0;\n"
        sau = "    sau_and_idau_cfg();\n"
        no_bl2 = "#if !defined(BL2)\n"
        cases = {
            "a second clock is compiled in": (ISOLATION, no_bl2, "#if 1\n"),
            "a second clock may be compiled in": (
                ISOLATION, no_bl2, "#ifdef X\n"),
            "the secure image writes the clock": (
                SPE_SYSTEM, vtor, vtor + write),
            "the secure image writes it whole": (
                ISOLATION, sau, sau + "    RCC_S->CFGR1 = 0;\n"),
            "the secure image clears a bit of it": (
                ISOLATION, sau, sau + "    RCC->CR &= ~RCC_CR_PLL1ON;\n"),
            "the secure image calls the HAL": (
                ISOLATION, sau, sau + "    HAL_RCC_DeInit();\n"),
            "the secure image takes the registers' address": (
                ISOLATION, sau, sau + "    p = RCC;\n"),
            "a macro writes the clock": (
                SPE_SYSTEM, vtor, "#define SLOW() RCC->CFGR1 = 0\n" + vtor),
            "BL2 writes a field twice": (SYSTEM, hpre, hpre + write),
            "BL2 writes a field under a condition": (
                SYSTEM, hpre, "  if (x) {\n" + hpre + "  }\n"),
            "BL2 leaves a field out": (SYSTEM, hpre, ""),
            "BL2 stops before the switch": (
                SYSTEM, "  MODIFY_REG(RCC->CFGR1, RCC_CFGR1_SW, "
                "(RCC_CFGR1_SW_1 | RCC_CFGR1_SW_0));\n", ""),
            "the PLL runs from another clock": (
                SYSTEM, "RCC_PLL1CFGR_PLL1SRC_0", "RCC_PLL1CFGR_PLL1SRC_1)"),
            "N comes from a macro": (SYSTEM, "(60U - 1UL)", "PLL_N"),
            "N's macro is defined away": (
                SYSTEM, "static void SetSysClock(void);\n",
                "#define MODIFY_REG(r, c, v)\n"),
            "BL2 may leave the clock as it was": (
                SYSTEM, call, "  if (x)\n" + call),
        }
        for form, change in cases.items():
            with self.subTest(form):
                self.assert_refused("hclk=240000000",
                                    "not a form this script knows", change)

    def test_a_directive_without_its_pair_is_refused_with_its_file(self):
        pinmux = "void pinmux_init_cfg(void)"
        for line in ("#else", "#elif defined(X)", "#endif", "#if defined(X)"):
            with self.subTest(line):
                got = self.run_script(
                    ["eth"], (TARGET, pinmux, line + "\n" + pinmux))
                self.assertEqual(got.returncode, 1, got.stderr)
                self.assertTrue(got.stderr.startswith("tfm-ns-needs.py: "),
                                got.stderr)
                self.assertIn("target_cfg.c: not a form this script knows",
                              got.stderr)
                self.assertEqual(got.stdout, "")

    def test_what_it_cannot_answer_is_refused_before_the_source_is_read(self):
        for needs, platform, why in (
                (["pb1"], PLATFORM, "pb1: not a need this script knows"),
                (["hclk"], PLATFORM, "hclk: not a need this script knows"),
                (["eth"], "arm/mps2/an521", "arm/mps2/an521: "),
                ([], PLATFORM, "usage: ")):
            with self.subTest(why):
                got = self.run_script(needs, platform=platform)
                self.assertNotEqual(got.returncode, 0)
                self.assertIn(why, got.stderr)
                self.assertEqual(got.stdout, "")

    def test_a_checkout_without_the_source_is_refused(self):
        with tempfile.TemporaryDirectory() as work:
            got = subprocess.run(
                [sys.executable, "-B", SCRIPT, PLATFORM, work, "eth"],
                capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(got.returncode, 1)
        self.assertTrue(got.stderr.startswith("tfm-ns-needs.py: "), got.stderr)
        self.assertIn("low_level_security.c", got.stderr)
        self.assertEqual(got.stdout, "")


if __name__ == "__main__":
    unittest.main()
