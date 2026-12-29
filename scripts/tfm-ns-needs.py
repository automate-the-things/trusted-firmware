#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""What a TF-M platform leaves the Non-secure image, read from its source.

    tfm-ns-needs.py PLATFORM WORK NEED...

WORK/tf-m is the TF-M checkout scripts/tfm-build.sh makes; no finished build is
needed. For each NEED the Secure side leaves to the Non-secure image the script
prints `<need>=ns`. It stops with the need's name, and prints nothing on
stdout, when the Secure side keeps one or the source states it in a form this
script does not know: a need is never granted by a guess.

The needs are those of the Ethernet transport on the STM32H573I-DK
(docs/ethernet-transport/engineering.md): eth, the pins (pa1 ... pg13), the
ports' clock enables (gpioa-clk ...), eth-clk, sbs-pmcr, ns-data and rng, and
the clock the image is built for: hclk=<Hz>, printed as it was asked, is
granted when that is the clock BL2's source sets and nothing in the platform
writes the clock again.

Two images decide them, in this order: BL2, then TF-M's secure image. What
BL2 compiles under MCUBOOT_EXT_LOADER is left out: that path starts ST's
loader and never the secure image. So is what the secure image compiles only
without BL2.
"""

import argparse
import os
import re
import sys

# The platforms whose source has the form read here, each with the directories
# under platform/ext/target/ that decide for it.
PLATFORMS = {
    "stm/stm32h573i_dk": ("stm/common/stm32h5xx", "stm/stm32h573i_dk"),
}

# The files that decide, under the platform's common directory, and the
# functions in them.
BL2 = "bl2/low_level_security.c"
TARGET = "secure/target_cfg.c"
ISOLATION = "secure/tfm_hal_isolation.c"
SYSTEM = "Device/Source/Templates/system_stm32h5xx.c"
BL2_ENTRY = "LL_SECU_ApplyRunTimeProtections"
SPE_ENTRY = "tfm_hal_set_up_static_boundaries"

# The one run-time condition a deciding statement may stand under: the first
# of the two passes over the same function. The second only checks.
CONFIG_PASS = "if(uFlowStage==FLOW_STAGE_CFG)"

# The names in a deciding statement that the platform's C files define
# themselves, each with the one value read here.
DEFINED = {
    "PERIPHERALS_BASE_NS_START": "(PERIPH_BASE_NS)",
    "PERIPHERALS_BASE_NS_END": "(0x4FFFFFFF)",
    "FLAG_NPRIV": "(1)",
    "FLAG_NSEC": "(1<<1)",
}

# The conditions that are false in the images read here.
LEFT_OUT = re.compile(r"(?:if\s+defined\s*\(\s*MCUBOOT_EXT_LOADER\s*\)"
                      r"|ifdef\s+MCUBOOT_EXT_LOADER"
                      r"|if\s+!\s*defined\s*\(\s*BL2\s*\)|ifndef\s+BL2)\s*")
DIRECTIVE = re.compile(r"\s*#\s*((if|ifdef|ifndef|elif|else|endif)?\b.*)")
# A macro's name and its body, without the parameters.
DEFINE = re.compile(r"define\s+(\w+)(?:\([^)]*\))?(.*)")
COMMENT_OR_TEXT = re.compile(
    r'"(?:\\.|[^"\\\n])*"' r"|'(?:\\.|[^'\\\n])*'" r"|//[^\n]*|/\*.*?\*/",
    re.DOTALL)
NUMBER = re.compile(r"(0[xX][0-9a-fA-F]+|0|[1-9][0-9]*)[uUlL]*")
ASSIGN = r"\s*([-+|&^]?=)(?!=)\s*([^;]*);"
# What leaves a function before its end; FIH_RET is TF-M's hardened return.
EXIT = re.compile(r"\b(?:return|goto|FIH_RET)\b")

# A statement that names a register of the system clock and does more than mask
# what it reads there.
CLOCK_WRITE = (r"(?<![^;{}])[^;{}]*\bRCC(?:_S|_NS)?\s*->\s*"
               r"(?:CR|CFGR1|CFGR2|HSICFGR|PLL1CFGR|PLL1DIVR|PLL1FRACR)\b"
               r"(?!\s*&(?!=))[^;{}]*;")
# The ways to the clock past that: the registers' address, and ST's HAL.
CLOCK_CALL = (r"\bRCC(?:_S|_NS)?\b(?!\s*->)"
              r"|\b(?:HAL_RCC_|LL_RCC_|LL_PLL_|__HAL_RCC_(?:PLL|SYSCLK|HSI_))"
              r"\w*")
HSI_HZ = 64000000
# What the clock follows from, without its spaces and in the order it is
# written: PLL1 on the HSI / m x n / p, and every bus at that clock over hpre.
CLOCK_STEPS = [re.compile(step) for step in (
    r"MODIFY_REG\(RCC->CR,RCC_CR_HSIDIV,RCC_HSI_DIV(?P<hsidiv>[1248])\);",
    r"SET_BIT\(RCC->CR,RCC_CR_HSION\);",
    r"MODIFY_REG\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1SRC,RCC_PLL1CFGR_PLL1SRC_0\);",
    r"SET_BIT\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1PEN\);",
    r"CLEAR_BIT\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1FRACEN\);",
    r"MODIFY_REG\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1M,"
    r"(?P<m>RCC_PLL1CFGR_PLL1M_Pos|[1-9][0-9]*U)<<RCC_PLL1CFGR_PLL1M_Pos\);",
    r"MODIFY_REG\(RCC->PLL1DIVR,RCC_PLL1DIVR_PLL1N,"
    r"\((?P<n>[1-9][0-9]*)U-1UL\)<<RCC_PLL1DIVR_PLL1N_Pos\);",
    r"MODIFY_REG\(RCC->PLL1DIVR,RCC_PLL1DIVR_PLL1P,"
    r"\((?P<p>[1-9][0-9]*)U-1UL\)<<RCC_PLL1DIVR_PLL1P_Pos\);",
    r"SET_BIT\(RCC->CR,RCC_CR_PLL1ON\);",
    r"MODIFY_REG\(RCC->CFGR2,RCC_CFGR2_HPRE,RCC_SYSCLK_DIV(?P<hpre>[0-9]+)\);",
    r"MODIFY_REG\(RCC->CFGR2,RCC_CFGR2_PPRE1,RCC_HCLK_DIV1\);",
    r"MODIFY_REG\(RCC->CFGR2,RCC_CFGR2_PPRE2,RCC_HCLK_DIV1\);",
    r"MODIFY_REG\(RCC->CFGR2,RCC_CFGR2_PPRE3,RCC_HCLK_DIV1\);",
    r"MODIFY_REG\(RCC->CFGR1,RCC_CFGR1_SW,\(RCC_CFGR1_SW_1\|RCC_CFGR1_SW_0\)\);",
)]
# ST's source takes M from the name of the field's position.
PLL1M_POS = "8U"
# The writes that leave the clock as it is: the HSI's reset trim, PLL1's other
# outputs and its input and VCO ranges, and the HSI48.
CLOCK_NEUTRAL = re.compile(
    r"MODIFY_REG\(RCC->HSICFGR,RCC_HSICFGR_HSITRIM,"
    r"0x40<<RCC_HSICFGR_HSITRIM_Pos\);"
    r"|SET_BIT\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1[QR]EN\);"
    r"|MODIFY_REG\(RCC->PLL1CFGR,RCC_PLL1CFGR_PLL1(RGE|VCOSEL),"
    r"\w+<<RCC_PLL1CFGR_PLL1\1_Pos\);"
    r"|MODIFY_REG\(RCC->PLL1DIVR,RCC_PLL1DIVR_PLL1([QR]),"
    r"\([0-9]+U-1UL\)<<RCC_PLL1DIVR_PLL1\2_Pos\);"
    r"|RCC->CR\|=RCC_CR_HSI48ON;")


class Refused(Exception):
    """The need is not the Non-secure image's, or not shown to be."""


def kept(statement):
    return Refused("the Secure side keeps it: " + " ".join(statement.split()))


def unknown(what):
    return Refused(what + ": not a form this script knows")


class Source:
    """One C file without its comments, its directives and what is left out.

    The body of each macro stands after the file's own text, as a statement
    under a condition: what a macro writes is seen, and grants nothing.
    """

    def __init__(self, target, name):
        with open(os.path.join(target, name), encoding="utf-8",
                  errors="replace") as f:
            text = f.read().replace("\\\n", " ")
        self.name = name
        lines, self.conditional, blocks, macros = [], [], [], []
        text = COMMENT_OR_TEXT.sub(
            lambda m: " " if m.group().startswith("/") else '""', text)
        for line in text.splitlines(keepends=True):
            directive = DIRECTIVE.match(line)
            if directive:
                self._enter(blocks, *directive.groups())
                define = DEFINE.match(directive.group(1))
                if define and "out" not in blocks:
                    macros.append(define.groups())
            elif "out" not in blocks:
                lines.append(line)
                self.conditional += ["other" in blocks] * len(line)
        if blocks:
            raise unknown("an #if without its #endif in " + self.name)
        bodies = "".join("\n%s;" % body for _, body in macros)
        self.text = "".join(lines) + bodies
        self.conditional += [True] * len(bodies)
        # The names whose value here is not the one this script reads.
        self.redefined = {name for name, body in macros
                          if "".join(body.split()) != DEFINED.get(name)}

    def _enter(self, blocks, directive, kind):
        """Follow a directive: what each open #if block now holds."""
        if kind in ("if", "ifdef", "ifndef"):
            left_out = LEFT_OUT.fullmatch(directive)
            blocks.append("out" if left_out else "other")
        elif kind and not blocks:
            raise unknown("an #%s without its #if in %s" % (kind, self.name))
        elif kind == "else" and blocks[-1] == "out":
            blocks[-1] = "live"
        elif kind == "elif":
            blocks[-1] = "other"
        elif kind == "endif":
            blocks.pop()

    def find(self, pattern):
        """Every match of `pattern`, in names that mean what they say."""
        for match in re.finditer(pattern, self.text):
            for name in re.findall(r"\w+", match.group()):
                if name in self.redefined:
                    raise unknown("`#define %s` in %s" % (name, self.name))
            yield match

    def body(self, function):
        """The (start, end) of the one definition of `function`."""
        found = list(re.finditer(r"\b%s\s*\([^;{}]*\)\s*\{" % function,
                                 self.text))
        if len(found) != 1 or self.conditional[found[0].start()]:
            raise unknown("the definition of %s in %s" % (function, self.name))
        start, depth = found[0].end(), 1
        for brace in re.finditer(r"[{}]", self.text[start:]):
            depth += 1 if brace.group() == "{" else -1
            if depth == 0:
                return start, start + brace.start()
        raise unknown("the end of %s in %s" % (function, self.name))

    def runs_in(self, function, match):
        """Whether the statement at `match` always runs when `function` does."""
        start, end = self.body(function)
        if not start <= match.start() < end or self.conditional[match.start()]:
            return False
        if EXIT.search(self.text, start, match.start()):
            return False
        above, since = [], start
        for mark in re.finditer(r"[;{}]", self.text[start:match.start()]):
            at = start + mark.start()
            if mark.group() == "{":
                above.append("".join(self.text[since:at].split()))
            elif mark.group() == "}":
                above.pop()
            since = at + 1
        # Text between the last `;` or brace and the statement is a condition
        # without braces.
        return (all(a == CONFIG_PASS for a in above)
                and not self.text[since:match.start()].strip())


class Platform:
    """The platform's own C sources, without ST's HAL."""

    def __init__(self, target, directories):
        self.sources = []
        for top in directories:
            for at, below, files in os.walk(os.path.join(target, top)):
                below[:] = sorted(d for d in below if d != "hal")
                at = os.path.relpath(at, target)
                self.sources += [Source(target, os.path.join(at, name))
                                 for name in sorted(files)
                                 if name.endswith(".c")]
        self.bl2, self.target, self.isolation, self.system = (
            Source(target, os.path.join(directories[0], name))
            for name in (BL2, TARGET, ISOLATION, SYSTEM))

    def statements(self, pattern):
        """Every (source, match) of `pattern` in the platform."""
        return [(source, match) for source in self.sources
                for match in source.find(pattern)]

    def the_statement(self, what, pattern, where, function):
        """The platform's one statement of `pattern`, always run there."""
        found = self.statements(pattern)
        if (len(found) != 1 or found[0][0].name != where.name
                or not where.runs_in(function, found[0][1])):
            raise unknown("%s, which %s in %s is to state once and "
                          "unconditionally" % (what, function, where.name))
        return found[0][1]

    @staticmethod
    def called(source, caller, function):
        if not any(source.runs_in(caller, call) for call in source.find(
                r"\b%s\s*\(\s*\)\s*;" % function)):
            raise unknown("%s without an unconditional call of %s in %s"
                          % (caller, function, source.name))

    def absent(self, pattern):
        for source, match in self.statements(pattern):
            raise unknown("`%s` in %s" % (match.group(), source.name))

    def sau_opens(self, base, limit):
        """The SAU table holds base..limit as Non-secure, not callable.

        Which of the SAU's regions holds it does not matter.
        """
        self.called(self.isolation, SPE_ENTRY, "sau_and_idau_cfg")
        entry = next(self.target.find(
            r"(?<=,)\s*%s\s*,\s*%s\s*,\s*TFM_FALSE\s*,"
            % (base, limit)), None)
        if not entry or self.target.conditional[entry.start()]:
            raise unknown("the SAU region of %s in %s"
                          % (base, self.target.name))

    # ---- the needs ----

    def peripheral(self, name):
        """A peripheral of the TZSC's third register, by its CMSIS name.

        BL2 writes the whole register; the secure image then changes one
        peripheral at a time.
        """
        self.sau_opens("PERIPHERALS_BASE_NS_START", "PERIPHERALS_BASE_NS_END")
        self.called(self.bl2, BL2_ENTRY, "gtzc_init_cfg")
        self.called(self.isolation, SPE_ENTRY, "gtzc_init_cfg")
        write = self.the_statement(
            "GTZC_TZSC1's SECCFGR3",
            r"\bGTZC_TZSC1(?:_S|_NS)?\s*->\s*SECCFGR3" + ASSIGN,
            self.bl2, "gtzc_init_cfg")
        secure = [term.strip() for term in write.group(2).split("|")]
        if write.group(1) != "=" or not all(
                re.fullmatch(r"GTZC_CFGR3_\w+_Msk", term) for term in secure):
            raise unknown("`%s` in %s" % (write.group(), self.bl2.name))

        changes = []
        for source, call in self.statements(
                r"\bHAL_GTZC_TZSC_ConfigPeriphAttributes\s*"
                r"\(\s*([^,;]*?)\s*,([^;]*)\)\s*;"):
            which = call.group(1)
            if which == "GTZC_PERIPH_" + name:
                changes.append((source, call))
            elif (not re.fullmatch(r"GTZC_PERIPH_[A-Z0-9_]+", which)
                    or which.endswith("_ALL")):
                raise unknown("`%s` in %s" % (call.group(), source.name))
        if not changes:
            if "GTZC_CFGR3_%s_Msk" % name in secure:
                raise kept(write.group())
            return

        if len(changes) > 1:
            raise unknown("%s's attributes, set more than once" % name)
        source, call = changes[0]
        attributes = {a.strip() for a in call.group(2).split("|")} & {
            "GTZC_TZSC_PERIPH_SEC", "GTZC_TZSC_PERIPH_NSEC"}
        if (len(attributes) != 1 or source.name != self.target.name
                or not source.runs_in("gtzc_init_cfg", call)):
            raise unknown("`%s` in %s" % (call.group(), source.name))
        if attributes == {"GTZC_TZSC_PERIPH_SEC"}:
            raise kept(call.group())

    def sbs_pmcr(self):
        """SBS_PMCR's ETH_SEL_PHY follows the MAC's own security, and the SBS
        clock enable is Secure once the SBS holds a Secure function (RM0481,
        SBS_PMCR and "Secure clock and reset")."""
        self.peripheral("ETHERNET")
        self.absent(r"\bSBS(?:_S|_NS)?\s*->\s*SECCFGR" + ASSIGN)
        self.absent(r"\bHAL_SBS_ConfigAttributes\b")

    def port(self, port, pin=None):
        """One pin of a GPIO port, or the port's clock enable, which is Secure
        once one pin of the port is (RM0481, "Secure clock and reset")."""
        self.sau_opens("PERIPHERALS_BASE_NS_START", "PERIPHERALS_BASE_NS_END")
        self.called(self.isolation, SPE_ENTRY, "pinmux_init_cfg")
        self.absent(r"\bHAL_GPIO_ConfigPinAttributes\b")
        write = self.the_statement(
            "GPIO%s's SECCFGR" % port,
            r"\bGPIO%s(?:_S|_NS)?\s*->\s*SECCFGR" % port + ASSIGN,
            self.target, "pinmux_init_cfg")
        value = NUMBER.fullmatch(write.group(2).strip())
        if write.group(1) != "=" or not value:
            raise unknown("`%s` in %s" % (write.group(), self.target.name))
        # A port without its clock ignores the write and keeps its reset
        # value, every pin Secure: the last switch before the write decides.
        switches = [switch for switch in self.target.find(
            r"\b__HAL_RCC_GPIO%s_CLK_(ENABLE|DISABLE)\s*\(\s*\)\s*;" % port)
                    if switch.start() < write.start()]
        if (not switches or switches[-1].group(1) != "ENABLE"
                or not self.target.runs_in("pinmux_init_cfg", switches[-1])):
            raise unknown("GPIO%s's SECCFGR written without its clock" % port)
        bits = int(value.group(1), 0)
        if bits if pin is None else bits >> pin & 1:
            raise kept(write.group())

    def ns_data(self):
        """NS_DATA_START .. NS_DATA_START + NS_DATA_SIZE - 1 in SRAM1."""
        self.sau_opens(
            "SRAM1_BASE_NS",
            r"\(\s*SRAM1_BASE_NS\s*\+\s*_SRAM1_SIZE_MAX\s*-\s*1\s*\)")
        self.called(self.isolation, SPE_ENTRY, "gtzc_init_cfg")
        alias = r"\s*-\s*NS_RAM_ALIAS\s*\(\s*0\s*\)\s*"
        call = self.the_statement(
            "the attributes of NS_DATA_START and NS_DATA_SIZE",
            r"\bgtzc_config_sram\s*\(\s*SRAM1_BASE\s*,\s*SRAM1_SIZE\s*,\s*"
            r"\(\s*NS_DATA_START" + alias + r"\)\s*,\s*"
            r"\(\s*NS_DATA_START\s*\+\s*NS_DATA_SIZE\s*-\s*1\s*\)" + alias
            + r",([\s\w|]*)\)\s*;",
            self.target, "gtzc_init_cfg")
        if "FLAG_NSEC" not in [f.strip() for f in call.group(1).split("|")]:
            raise kept(call.group())

    def hclk(self, asked):
        """The clock of the core and every bus is `asked`: BL2 sets it once,
        and nothing in the platform writes it again."""
        self.called(self.system, "SystemInit", "SetSysClock")
        self.absent(CLOCK_CALL)
        steps, read = iter(CLOCK_STEPS), {}
        for source, write in self.statements(CLOCK_WRITE):
            statement = "".join(write.group().split())
            if (source.name != self.system.name
                    or not source.runs_in("SetSysClock", write)):
                raise unknown("`%s` in %s" % (statement, source.name))
            if CLOCK_NEUTRAL.fullmatch(statement):
                continue
            step = next(steps, None)
            taken = step and step.fullmatch(statement)
            if not taken:
                raise unknown("`%s` in %s" % (statement, source.name))
            read.update(taken.groupdict())
        if next(steps, None):
            raise unknown("a clock that is not set to its end in "
                          + self.system.name)
        if not read["m"].endswith("U"):
            read["m"] = PLL1M_POS
        multiplied = HSI_HZ * int(read["n"])
        divided = (int(read["hsidiv"]) * int(read["m"].rstrip("U"))
                   * int(read["p"]) * int(read["hpre"]))
        if multiplied != asked * divided:
            raise Refused("BL2 leaves the clock at %d Hz, in %s"
                          % (multiplied // divided, self.system.name))


def needs():
    """Each need's name and the reading that grants or refuses it."""
    table = {
        "eth": lambda p: p.peripheral("ETHERNET"),
        # The MAC's clock enables are Secure exactly when the MAC is (RM0481,
        # "Secure clock and reset").
        "eth-clk": lambda p: p.peripheral("ETHERNET"),
        "sbs-pmcr": Platform.sbs_pmcr,
        "ns-data": Platform.ns_data,
        "rng": lambda p: p.peripheral("RNG"),
    }
    for port, pins in (("A", (1, 2, 7)), ("C", (1, 4, 5)), ("G", (11, 12, 13))):
        table["gpio%s-clk" % port.lower()] = (
            lambda p, port=port: p.port(port))
        for pin in pins:
            table["p%s%d" % (port.lower(), pin)] = (
                lambda p, port=port, pin=pin: p.port(port, pin))
    return table


def reading(table, need):
    """The reading of `need`, or None: the clock's name carries its value."""
    hclk = re.fullmatch(r"hclk=([1-9][0-9]*)", need)
    return (lambda p: p.hclk(int(hclk.group(1)))) if hclk else table.get(need)


def die(message):
    sys.exit("tfm-ns-needs.py: " + message)


def main():
    table = needs()
    parser = argparse.ArgumentParser(prog="tfm-ns-needs.py")
    parser.add_argument("platform", metavar="PLATFORM")
    parser.add_argument("work", metavar="WORK")
    parser.add_argument("needs", metavar="NEED", nargs="+",
                        help="one of: %s hclk=<Hz>" % " ".join(sorted(table)))
    args = parser.parse_args()
    if args.platform not in PLATFORMS:
        die("%s: not a platform whose source this script reads"
            % args.platform)
    readings = []
    for need in args.needs:
        readings.append(reading(table, need))
        if not readings[-1]:
            die("%s: not a need this script knows" % need)

    target = os.path.join(args.work, "tf-m", "platform", "ext", "target")
    try:
        platform = Platform(target, PLATFORMS[args.platform])
    except OSError as e:
        die("%s: %s" % (e.filename, e.strerror))
    except Refused as why:
        die(str(why))
    for need, read in zip(args.needs, readings):
        try:
            read(platform)
        except Refused as why:
            die("%s: %s" % (need, why))
    for need in args.needs:
        print(need if "=" in need else need + "=ns")


if __name__ == "__main__":
    main()
