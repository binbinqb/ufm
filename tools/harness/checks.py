"""本地主机检查。命令和测试入口由检查器固定。"""
import json
import os
from pathlib import Path
import subprocess
import sys


DBC = "tools/can_dbc_tools"
SPARSE = "test_evb_startup.TestEvbStartup.test_comm_sparse_routes"
SUITE = Path(__file__).with_name("suite.py").resolve()


def require_coverage(baseline, candidate):
    missing = sorted(set(baseline) - set(candidate))
    if missing:
        raise ValueError(f"缺少基线用例 {missing}")


class Checks:
    def __init__(self, output):
        self.output = output
        self.steps = []

    def run(self, name, cwd, args, *, suite=None, assertion=None, timeout=180):
        log = self.output / (name + ".log")
        results = self.output / (name + ".json")
        if suite:
            args = [sys.executable, "-B", str(SUITE), suite, str(results)]
        step = dict(name=name, cwd=str(cwd), command=args, log=log.name, status="FAIL")
        self.steps.append(step)
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", PYTHONIOENCODING="utf-8")
        with log.open("wb") as stream:
            try:
                rc = subprocess.run(args, cwd=cwd, stdout=stream, stderr=subprocess.STDOUT,
                                    env=env, timeout=timeout).returncode
            except subprocess.TimeoutExpired:
                step["status"] = "TIMEOUT"
                raise
        step["exit"] = rc
        if suite:
            step.update(json.loads(results.read_text(encoding="utf-8")))
            if step["skipped"] or not step["ids"]:
                raise ValueError(f"{name} 包含跳过项或未发现用例")
        if assertion:
            step["expected_assertion"] = assertion
            if (rc != 1 or step["ids"] != [SPARSE] or step["errors"] != [SPARSE]
                    or assertion.encode() not in log.read_bytes()):
                raise ValueError(f"{name} 未检出指定断言，见 {log}")
            step["status"] = "DETECTED"
        elif rc:
            raise ValueError(f"{name} 失败，见 {log}")
        else:
            step["status"] = "PASS"
        print(name, step["status"], len(step.get("ids", [])) or "", flush=True)
        return step.get("ids", [])

    def sparse(self, name, root, assertion=None):
        return self.run(name, root / DBC / "tests", [], suite=SPARSE, assertion=assertion)

    def host(self, prefix, root):
        build = self.run(prefix + "-build", root, [], suite="scripts/tests")
        command = [sys.executable, "-B", DBC, "check"]
        self.run(prefix + "-bench", root, command)
        self.run(prefix + "-evb", root, command + ["src/tasks/cvm0146_evb/config/cvm0146_evb.json"])
        self.run(prefix + "-gcc", root, [
            "gcc", "-std=c99", "-Os", "-Wall", "-Wextra", "-Wconversion", "-Wshadow",
            "-Werror", "-pedantic", "-Isrc/include", "-fsyntax-only",
            "src/mid/dbc/dbc_comm.c", "src/mid/dbc/dbc_rx.c", "src/mid/dbc/dbc_tx.c"])
        comm = self.run(prefix + "-comm", root / DBC, [], suite="tests")
        require_coverage([SPARSE], comm)
        return build, comm
