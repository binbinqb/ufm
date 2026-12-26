/*
*	miaofng@2023-03-31 initial version
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include "ulp/scope.h"
#include <string.h>
#include <stdarg.h>
#include "linux/list.h"
#include "shell/cmd.h"

typedef struct {
	char name[16];
	struct list_head list;
} scope_ch_t;

static uint16_t scope_depth;
static uint16_t scope_wpos;
static uint16_t scope_ms;
static uint8_t scope_busy;

static const char * const scope_propert_names[] = SCOPE_PROP_NAMES;
static scope_config_t scope_propert = {
	.depth = SCOPE_DEPTH_DEF,
	.dtms  = 1,
};

LIST_HEAD(scope_ch_free);
LIST_HEAD(scope_ch_busy);

int scope_prop_get(int prop, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, prop);

	switch(prop) {
	case SCOPE_DEPTH:
		{
			int *depth = va_arg(args, int *);
			*depth = scope_propert.depth;
		}
		break;
	case SCOPE_DTMS:
		{
			int *dtms = va_arg(args, int *);
			*dtms = scope_propert.dtms;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	va_end(args);
	return ecode;
}

int scope_prop_set(int prop, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, prop);

	switch(prop) {
	case SCOPE_DEPTH:
		{
			int depth = va_arg(args, int);
			sys_verify(depth > 1);
			scope_propert.depth = depth;
		}
		break;
	case SCOPE_DTMS:
		{
			int dtms = va_arg(args, int);
			sys_verify(dtms >= 0);
			dtms = (dtms < 1) ? 1 : dtms;
			scope_propert.dtms = dtms;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	va_end(args);
	return ecode;
}

static int scope_on_samp(void)
{
	int ms_next = 0;
	struct list_head *pos;
	sys_verify(scope_busy);

	list_for_each(pos, &scope_ch_busy) {
		scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
		float *wave = (float *) &ch[1];
		wave[scope_wpos] = adc_read(adc_cmd, ch->name);
	}

	scope_wpos += 1;
	sys_verify(scope_wpos < scope_depth);

	ms_next = scope_ms;
error:
	return ms_next;
}

static scope_ch_t *scope_fetch(void)
{
	scope_ch_t *ch = NULL;
	if(list_empty(&scope_ch_free)) {
		ch = sys_malloc(sizeof(scope_ch_t) + sizeof(float) * scope_depth);
		sys_verify(ch != NULL);
		list_add_tail(&ch->list, &scope_ch_busy);
	}
	else {
		ch = list_first_entry(&scope_ch_free, scope_ch_t, list);
		list_move_tail(&ch->list, &scope_ch_busy);
	}

	memset(ch->name, 0x00, sizeof(ch->name));
error:
	return ch;
}

int scope_init(void)
{
	struct list_head *pos;
	struct list_head *tmp;

	//move all from busy to free list
	list_for_each_safe(pos, tmp, &scope_ch_busy) {
		list_move(pos, &scope_ch_free);
	}

	//release the ch memory
	if(scope_propert.depth != scope_depth) {
		scope_depth = scope_propert.depth;
		list_for_each_safe(pos, tmp, &scope_ch_free) {
			scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
			list_move(pos, &scope_ch_free);
			sys_free(ch);
		}
	}

	return 0;
}

int scope_probe(const char *signal)
{
	int ecode = -1;
	scope_ch_t *ch = scope_fetch();
	sys_verify(ch != NULL);

	strcpy(ch->name, signal);
	ecode = 0;
error:
	return ecode;
}

int scope_start(void)
{
	int ecode = -1;
	if(!list_empty(&scope_ch_busy)) {
		scope_ms = scope_propert.dtms;
		scope_wpos = 0;
		scope_busy = 1;
		sys_alarm(scope_ms, scope_on_samp);
		ecode = 0;
	}

	return ecode;
}

int scope_stop(void)
{
	scope_busy = 0;
	return 0;
}

int scope_is_busy(void)
{
	return scope_busy;
}

static int cmd_scope_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"scope info                 list scope status info\n"
		"scope list                 list all scope channels in use\n"
		"scope read [s [n]]         read waveform data(s.def=0, n.def=to_last)\n"
		"scope rwav idx             read waveform record[idx]\n"
		"scope busy                 query scope is busy or not\n"
		"scope meas [mS]            measure the waveform info(default = -10*scope_ms)\n"
		"scope prop [depth [100]]   get/set scope properties like depth/dtms/..\n"
		"scope probe s0 ..          ch1=s0, ch2=...\n"
		"scope start [dtms]         start capture now\n"
		"scope stop                 stop capture now\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_LIST,
		CMD_READ,
		CMD_RWAV,
		CMD_BUSY,
		CMD_MEAS,
		CMD_PROP,
		CMD_PROBE,
		CMD_START,
		CMD_STOP
	};

	const char *cmd_list[] = {
		"info", "list", "read", "rwav", "busy", "meas",
		"prop", "probe", "start", "stop"
	};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_CNDS;

	sys_verify(adc_cmd != NULL);
	emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		{
			struct list_head *pos;
			int n = sprintf(sys_line, "<+0, {'depth':%d, 'used':%d, 'dtms':%d, 'busy':%d, 'wave':[",
				scope_depth,
				scope_wpos,
				scope_ms,
				scope_busy
			);

			list_for_each(pos, &scope_ch_busy) {
				scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
				n += sprintf(&sys_line[n], "'%s', ", ch->name);
			}

			n += sprintf(&sys_line[n], "]}\n");
			printf(sys_line);
		}
		return 0;
	case CMD_LIST:
		{
			struct list_head *pos;
			int i = 0;
			list_for_each(pos, &scope_ch_busy) {
				scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
				printf("<%+d, '%s'\n", i, ch->name);
				i += 1;
			}
		}
		return 0;
	case CMD_READ:
		{
			int s = 0; //start
			int e = scope_wpos;
			if(argc > 2) {
				sys_verify(!xtoi(argv[2], &s));
				if(s < 0) s = scope_wpos + s;
				s = (s < 0) ? 0 : s;

				if(argc > 3) {
					int n;
					sys_verify(!xtoi(argv[3], &n));
					sys_verify(n > 0);
					e = s + n;
					e = (e > scope_wpos) ? scope_wpos : e;
				}
			}

			if(s >= e) {
				printf("<+0, {}\n");
			}
			else {
				for(int i = s; i < e; i ++) {
					struct list_head *pos;
					int bytes = sprintf(sys_line, "<+0, {'ms':'%04d', ", i*scope_ms);
					list_for_each(pos, &scope_ch_busy) {
						scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
						float *wave = (float *) &ch[1];
						bytes += sprintf(sys_line + bytes, "'%s':%.3f, ", ch->name, wave[i]);
					}
					sprintf(sys_line + bytes, "}\n");
					printf(sys_line);
				}
			}
		}
		return 0;
	case CMD_RWAV:
		{
			int n, idx = 0;
			struct list_head *pos;
			sys_verify(argc > 2);
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < scope_wpos);

			n = sprintf(sys_line, "<+0, {'idx':%d, 'used':%d, 'busy':%d, 'wave': [",
				idx,
				scope_wpos,
				scope_busy
			);
			list_for_each(pos, &scope_ch_busy) {
				scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
				float *wave = (float *) &ch[1];
				n += sprintf(&sys_line[n], "%.6f, ", wave[idx]);
			}
			sprintf(&sys_line[n], "]}\n");
			printf(sys_line);
		}
		return 0;
	case CMD_BUSY:
		printf("<+0, {'busy':%d}\n", scope_busy);
		return 0;
	case CMD_MEAS:
		{
			int start = scope_wpos - 10;
			int end = scope_wpos;
			if(argc > 2) {
				int ms;
				sys_verify(!xtoi(argv[2], &ms));
				if(ms > 0) {end = ms / scope_ms; start = 0;}
				else start = scope_wpos + ms / scope_ms;
			}

			start = (start < 0) ? 0 : start;
			end   = (end > scope_wpos) ? scope_wpos : end;
			start = (start >= end) ? (end - 1) : start;

			struct list_head *pos;
			int bytes = sprintf(sys_line, "<+0, {");
			list_for_each(pos, &scope_ch_busy) {
				scope_ch_t *ch = list_entry(pos, scope_ch_t, list);
				float *wave = (float *) &ch[1];
				float sum = 0;
				for(int i = start; i < end; i ++) {
					sum += wave[i];
				}

				bytes += sprintf(sys_line + bytes, "'%s':%.3f, ", ch->name, sum / (end - start));
			}
			sprintf(sys_line + bytes, "}\n");
			printf(sys_line);
		}
		return 0;

	case CMD_START:
		if(argc > 2) {
			int dtms = -1;
			sys_verify(!xtoi(argv[2], &dtms));
			sys_verify(!scope_prop_set(SCOPE_DTMS, dtms));
		}

		emsg = CMD_ERR_EXEC;
		sys_verify(!scope_start());
		break;
	case CMD_STOP:
		scope_stop();
		break;
	case CMD_PROBE:
		sys_verify(argc > 2);
		scope_init();
		for(int i = 2; i < argc; i ++) {
			sys_verify(!scope_probe(argv[i]));
		}
		break;
	case CMD_PROP:
		if(argc > 2) {
			int pval;
			int prop = in_list_str(
				argv[2],
				scope_propert_names,
				SCOPE_PROP_NR
			);

			sys_verify(prop >= 0);
			sys_verify(argc > 3);
			sys_verify(!xtoi(argv[3], &pval));
			sys_verify(!scope_prop_set(prop, pval));
		}
		else {
			printf("<+0, {'depth':%d, 'dtms':%d}\n",
				scope_propert.depth,
				scope_propert.dtms
			);
			return 0;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_scope = {"scope", cmd_scope_func, "scope i/f commands"};
DECLARE_SHELL_CMD(cmd_scope)
