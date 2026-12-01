"""Exercise the patched RTL8221B initialization with simulated PHY failures."""
import errno
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent


class RTL8221BInitialization(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc')
        if not compiler or not shutil.which('patch'):
            raise unittest.SkipTest('Requires a C compiler and patch.')

        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        directory = Path(cls.temporary.name)
        # The EEE patch contains the complete function. Apply the recovery
        # patch to its postimage so the harness executes the shipped C code.
        eee_patch = ROOT / 'patches/kernel/020-realtek-rtl8221b-enable-phy-mode-eee.patch'
        lines = eee_patch.read_text().splitlines(True)
        start = lines.index(' static int rtl822xb_config_init(struct phy_device *phydev)\n')
        end = lines.index(' }\n', start) + 1
        source = directory / 'drivers/net/phy/realtek/realtek_main.c'
        source.parent.mkdir(parents=True)
        source.write_text(''.join(line[1:] for line in lines[start:end]
                                  if line.startswith((' ', '+'))))
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', str(
            ROOT / 'patches/kernel/030-realtek-rtl8221b-retry-serdes-timeout.patch')],
            cwd=directory, check=True, capture_output=True)

        program = r'''
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#define RATE_MATCH_PAUSE 1
#define AUTONEG_DISABLE 0
#define MDIO_MMD_VEND2 31
#define RTL8221B_PHYCR2 0xa432
#define RTL8221B_PHYCR2_PHY_EEE_ENABLE (1 << 5)
struct phy_device { bool is_c45; int rate_matching; int autoneg; };
static int first, second, calls, eee_result, restart_result;
static int rtl822x_set_serdes_option_mode(struct phy_device *phy, bool gen1)
{
    puts("serdes");
    return calls++ ? second : first;
}
static void phydev_warn(struct phy_device *phy, const char *message)
{
    puts("warn");
}
static void phy_device_reset(struct phy_device *phy, int assert)
{
    puts(assert ? "assert" : "deassert");
}
static int phy_modify_mmd_changed(struct phy_device *phy, int dev, int reg,
                                  int mask, int value)
{
    puts("eee");
    return eee_result;
}
static int genphy_c45_restart_aneg(struct phy_device *phy)
{
    puts("aneg");
    return restart_result;
}
'''
        program += source.read_text()
        program += r'''
int main(int argc, char **argv)
{
    if (argc != 8) return 1;
    first = atoi(argv[1]);
    second = atoi(argv[2]);
    struct phy_device phy = {atoi(argv[3]), atoi(argv[4]), atoi(argv[6])};
    eee_result = atoi(argv[5]);
    restart_result = atoi(argv[7]);
    printf("result=%d\n", rtl822xb_config_init(&phy));
    return 0;
}
'''
        harness = directory / 'initialization.c'
        harness.write_text(program)
        cls.executable = directory / 'initialization'
        subprocess.run([compiler, '-std=c99', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', str(harness), '-o', str(cls.executable)],
                       check=True, capture_output=True)

    def invoke(self, first=0, second=0, c45=1, rate=1, eee=1, autoneg=1, restart=0):
        args = map(str, (first, second, c45, rate, eee, autoneg, restart))
        return subprocess.check_output([str(self.executable), *args], text=True).split()

    def test_success_needs_no_reset(self):
        self.assertEqual(self.invoke(), ['serdes', 'eee', 'aneg', 'result=0'])

    def test_timeout_recovers_before_enabling_eee(self):
        self.assertEqual(self.invoke(first=-errno.ETIMEDOUT), [
            'serdes', 'warn', 'assert', 'deassert', 'serdes', 'eee', 'aneg', 'result=0'])

    def test_retry_is_bounded_and_propagates_failure(self):
        for error in (-errno.ETIMEDOUT, -errno.EIO):
            with self.subTest(error=error):
                self.assertEqual(self.invoke(first=-errno.ETIMEDOUT, second=error), [
                    'serdes', 'warn', 'assert', 'deassert', 'serdes', f'result={error}'])

    def test_other_errors_and_clause22_do_not_reset(self):
        for error, c45 in [(-errno.EIO, 1), (-errno.ENODEV, 1), (-errno.ETIMEDOUT, 0)]:
            with self.subTest(error=error, c45=c45):
                self.assertEqual(self.invoke(first=error, c45=c45),
                                 ['serdes', f'result={error}'])

    def test_eee_errors_do_not_trigger_serdes_retry(self):
        for stage in ('eee', 'restart'):
            with self.subTest(stage=stage):
                expected = ['serdes', 'eee'] + (['aneg'] if stage == 'restart' else [])
                self.assertEqual(self.invoke(**{stage: -errno.ETIMEDOUT}),
                                 [*expected, f'result={-errno.ETIMEDOUT}'])

    def test_eee_conditions_survive_recovery(self):
        prefix = ['serdes', 'warn', 'assert', 'deassert', 'serdes']
        self.assertEqual(self.invoke(first=-errno.ETIMEDOUT, rate=0), [*prefix, 'result=0'])
        for options in ({'eee': 0}, {'autoneg': 0}):
            with self.subTest(options=options):
                self.assertEqual(self.invoke(first=-errno.ETIMEDOUT, **options),
                                 [*prefix, 'eee', 'result=0'])


if __name__ == '__main__':
    unittest.main()
