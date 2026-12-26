"""Positive source audit and deliberate legacy / inlined-MMIO bypass controls."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from flash_owner_guard import audit, source_violations, ROOT


class FlashOwnerTest(unittest.TestCase):
    def test_source_boundary(self):
        self.assertEqual(audit(), [])

    def test_legacy_and_inline_bypass(self):
        sources = (
            '#include "flash_drv.h"\nvoid misuse(FlashDrvType *obj) { FlashDrv_Read1sSection(obj, (void *)0x10010000, 8); }\n',
            '#include "ftfc_reg.h"\nvoid misuse(FtfcRegType *reg) { FtfcReg_SetFstatCcif(reg, 1); }\n',
        )
        sdk = ROOT / 'src/cpu/cvm0146/sdk'
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            for source in sources:
                with self.subTest(source=source):
                    path = tmp / 'misuse.c'
                    path.write_text(source, encoding='ascii')
                    obj = tmp / 'misuse.o'
                    subprocess.run(['gcc', '-DMCU_CVM0146FMLQ', '-std=c99', '-O2', '-I', sdk / 'drivers/flash',
                                    '-I', sdk / 'reg', '-c', path, '-o', obj], check=True)
                    symbols = subprocess.check_output(['nm', '-u', obj], text=True)
                    if 'FlashDrv_' in source:
                        self.assertIn('FlashDrv_Read1sSection', symbols)
                    else:
                        # always_inline is real: a symbol-only linker audit cannot detect this write.
                        self.assertNotIn('FtfcReg_SetFstatCcif', symbols)
                    self.assertTrue(source_violations('project/example/misuse.c', source))
        for alias in ('#define P FTFC\n', 'reg->FCCOB[0] = 1;',
                      '*(volatile unsigned *)0x40020004U = 0;', '#define CACHE 0x14000000UL',
                      'ftfc_program_checked(obj, addr, data);',
                      '#include "flash_ftfc_cvm0146.h"',
                      'extern int ftfc_read_checked(void *, unsigned, void *);'):
            self.assertTrue(source_violations('project/example/misuse.c', alias), alias)


if __name__ == '__main__':
    unittest.main()
