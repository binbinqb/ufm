from pathlib import Path
import subprocess
import time


if __name__ == '__main__':
	root = Path(__file__).resolve().parent.parent
	commit = subprocess.check_output(
		["git", "log", "-1", "--format=%h %H"], cwd=root, text=True
	)
	version_git, version_git_long = commit.split()
	build_time = time.strftime("%Y-%m-%d %X")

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

	(root / "version.h").write_text(lines, encoding="ascii")
