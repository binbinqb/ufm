from pathlib import Path
import argparse
import os
import subprocess
import time


if __name__ == '__main__':
	parser = argparse.ArgumentParser()
	parser.add_argument("--export", action="store_true")
	parser.add_argument("--output-dir", type=Path)
	args = parser.parse_args()
	root = Path(__file__).resolve().parent.parent
	output = args.output_dir or root
	if args.export:
		output = root / "export-src"
	commit = subprocess.check_output(
		["git", "log", "-1", "--format=%h %H"], cwd=root, text=True
	)
	version_git, version_git_long = commit.split()
	# 同批构建可使用相同的 UTC 时间，便于逐字节核对导出固件。
	if "SOURCE_DATE_EPOCH" in os.environ:
		stamp = time.gmtime(int(os.environ["SOURCE_DATE_EPOCH"]))
	else:
		stamp = time.localtime()
	build_time = time.strftime("%Y-%m-%d %H:%M:%S", stamp)

	lines = """/*auto generate by prebuild.py
do not modify*/

#ifndef __VERSON_H__
#define __VERSON_H__

#define CONFIG_VERSION_INT $VERSION_GIT_INT
#define CONFIG_VERSION_GIT "$VERSION_GIT"
#define CONFIG_VERSION "$VERSION"

#endif
	"""

	lines = lines.replace("$VERSION_GIT_INT", "0x%08X" % int(version_git, 16))
	lines = lines.replace("$VERSION_GIT", version_git_long)
	version = "%s(%s)" % (version_git, build_time)
	lines = lines.replace("$VERSION", version)
	print(lines)

	(output / "version.h").write_text(lines, encoding="ascii")
