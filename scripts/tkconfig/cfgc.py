import sys

def convert_config_to_c(config_file, output_file):
    """
    将 .config 文件转换为 .c 文件的内容
    :param config_file: 输入的 .config 文件路径
    :param output_file: 输出的 .c 文件路径
    """
    with open(config_file, encoding="utf-8") as source:
        lines = source.readlines()

    with open(output_file, "w", encoding="utf-8") as output:
        output.write("/* Automatically generated from .config */\n#pragma once\n")
        for line in lines:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            name, value = line.split("=", 1)
            if value == "n":
                continue
            if value == "y":
                value = "1"
            # 字符串在 .config 里已经带引号。
            output.write(f"#define {name} {value}\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: cfgc.py .config autoconfig.h")
    convert_config_to_c(sys.argv[1], sys.argv[2])
