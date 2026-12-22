"""在检查指定的工作目录中运行 unittest，输出实际执行的用例。"""
import json
from pathlib import Path
import sys
import unittest


class Result(unittest.TextTestResult):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.ids = []

    def startTest(self, test):
        self.ids.append(test.id())
        super().startTest(test)


if __name__ == "__main__":
    target, output = sys.argv[1:]
    sys.path.insert(0, str(Path.cwd()))
    loader = unittest.TestLoader()
    if Path(target).is_dir():
        tests = loader.discover(target)
    else:
        tests = loader.loadTestsFromName(target)
    result = unittest.TextTestRunner(resultclass=Result, verbosity=2).run(tests)
    data = {
        "ids": result.ids,
        "skipped": [(test.id(), reason) for test, reason in result.skipped],
        "failures": [test.id() for test, _ in result.failures],
        "errors": [test.id() for test, _ in result.errors],
    }
    Path(output).write_text(json.dumps(data, indent=2), encoding="utf-8")
    sys.exit(int(not result.wasSuccessful() or not result.ids or bool(result.skipped)))
