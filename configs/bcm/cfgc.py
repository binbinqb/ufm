import sys

def convert_config_to_c(config_file, output_file):
    """
    将 .config 文件转换为 .c 文件的内容
    :param config_file: 输入的 .config 文件路径
    :param output_file: 输出的 .c 文件路径
    """
    try:
        # 显式指定编码为 utf-8
        with open(config_file, 'r', encoding='utf-8') as f:
            config_lines = f.readlines()

        with open(output_file, 'w', encoding='utf-8') as f:
            f.write("/* Automatically generated from .config */\n")
            f.write("#ifndef __CONFIG_H__\n")
            f.write("#define __CONFIG_H__\n\n")

            for line in config_lines:
                line = line.strip()
                if not line or line.startswith("#"):
                    continue  # 忽略空行和注释

                if "=y" in line:
                    # 处理形如 CONFIG_XXX=y 的配置项
                    config_name = line.split("=y")[0]
                    f.write(f"#define {config_name} 1\n")
                elif "=n" in line:
                    # 处理形如 CONFIG_XXX=n 的配置项
                    config_name = line.split("=n")[0]
                    f.write(f"#define {config_name} 0\n")
                elif "=" in line:
                    # 处理形如 CONFIG_XXX=value 的配置项
                    config_name, config_value = line.split("=", 1)
                    if config_value.isdigit():
                        f.write(f"#define {config_name} {config_value}\n")
                    else:
                        f.write(f'#define {config_name} "{config_value}"\n')

            f.write("\n#endif /* __CONFIG_H__ */\n")

        print(f"Successfully converted {config_file} to {output_file}")

    except Exception as e:
        print(f"Error: {e}")

if __name__ == "__main__":
    if len(sys.argv) != 3:
        print("Usage: python config_to_c.py <input.config> <output.c>")
    else:
        convert_config_to_c(sys.argv[1], sys.argv[2])