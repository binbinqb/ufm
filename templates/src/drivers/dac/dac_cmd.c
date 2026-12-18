/*
*	miaofng@2021-02-16 initial version
*/

#include "ulp/sys.h"
#include "ulp/dac.h"
#include "shell/cmd.h"
#include <string.h>

__weak const dac_t *dac_cmd = NULL;

static void cmd_dac_dumps(void)
{
	const dac_cfg_t *cfg = dac_cmd->get_cfg();
	const dac_ch_t *ch_list = cfg->ch_list;
	printf("------------DAC[%d]------------\n", cfg->nr_of_ch);
	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		printf("%02d: {'dacx': %2d, 'gain':%6.3f, 'name':'%s'}\n",
			i,
			ch_list[i].dacx,
			ch_list[i].gain,
			ch_list[i].name
		);
	}
}

static int cmd_dac_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"DAC LIST               dump all dac channels\n"
		"DAC VDP=0.6 [VDN=0.6]  set dac ch 'VDP' to 0.6v\n"
		"DAC VDP                get dac ch 'VDP' out\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		if(dac_cmd) {
			cmd_dac_dumps();
		}
		return 0;
	}

	enum {
		CMD_LIST,
	};

	const char *cmd_list[] = {"LIST"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	sys_verify(dac_cmd != NULL);

	switch(cmd) {
	case CMD_LIST:
		cmd_dac_dumps();
		break;
	default:
		{
			int has_read = 0;
			for(int i = 1; i < argc; i ++) {
				char *name = argv[i];
				char *p = strchr(name, '=');
				if(p == NULL) { //get
					float vget;
					emsg = CMD_ERR_EXEC;
					sys_verify(dac_cmd->get != NULL);
					sys_verify(!dac_cmd->get(name, &vget));
					printf("<+0, {'%s':%.3f}\n", name, vget);
					has_read = 1;
				}
				else { //set
					float vset;
					emsg = CMD_ERR_PARA;
					sys_verify(sscanf(&p[1], "%f", &vset) == 1);
					{
						*p = '\0';
						int ecode = dac_cmd->set(name, vset);
						*p = '=';
						emsg = CMD_ERR_EXEC;
						sys_verify(!ecode);
					}
				}
			}
			if(has_read) return 0;
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_dac = {"DAC", cmd_dac_func, "dac debug commands"};
DECLARE_SHELL_CMD(cmd_dac)
