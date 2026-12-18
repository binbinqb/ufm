"use strict";
(() => {
  const el = id => document.getElementById(id);
  const dialog = el("rte");
  const types = ["bool","enum","float", ...[8,16,32,64].flatMap(n => ["uint"+n+"_t","int"+n+"_t"])];
  types.forEach(t => el("rType").add(new Option(t,t)));
  let rows, options, current, dirty;
  const key = r => JSON.stringify([r.channel,r.message,r.signal,r.direction]);
  const title = r => "CAN"+r.channel+" · "+r.message+"."+r.signal;
  const target = row => row.binding && options.find(o => key(o.ref) === key(row.binding));
  function note(message, error=false) {
    el("rNote").textContent = message;
    el("rNote").classList.toggle("error",error);
  }
  function list() {
    const query = el("rFind").value.trim().toLowerCase();
    const filter = el("rFilter").value;
    const container = el("rList");
    container.replaceChildren();
    for (const row of rows) {
      const desc = row.spec.type + (row.binding ? " · "+title(row.binding) : "");
      if ((filter && filter !== row.dir) || !(row.name+" "+desc).toLowerCase().includes(query)) continue;
      const btn = document.createElement("button");
      if (row === current) btn.className = "active";
      btn.title = row.name+" · "+desc;
      btn.innerHTML = "<b>"+({in:"RX",out:"TX",local:"内部"})[row.dir]+"</b><strong class='mono'>"+
        esc(row.name || "未命名")+"</strong><small>"+esc(desc)+"</small>";
      btn.onclick = () => select(row);
      container.append(btn);
    }
    el("rCount").textContent = container.childElementCount+" / "+rows.length+" 个信号";
  }
  function mappings() {
    const select = el("rTarget");
    const local = current.dir === "local";
    select.hidden = el("rSearch").hidden = local;
    const q = el("rSearch").value.toLowerCase().trim();
    const used = new Set(rows.filter(r => r !== current && r.binding).map(r => key(r.binding)));
    select.replaceChildren(new Option("选择 DBC 信号",""));
    options.forEach((o,i) => {
      if (o.ref.direction !== current.dir) return;
      const selected = current.binding && key(o.ref) === key(current.binding);
      if (!selected && !title(o.ref).toLowerCase().includes(q)) return;
      const taken = used.has(key(o.ref));
      const opt = new Option(title(o.ref)+" · "+o.type+(taken?"（已占用）":""),i);
      opt.disabled = taken;
      select.add(opt);
      if (selected) opt.selected = true;
    });
    const o = target(current);
    el("rHint").textContent = local ? "仅供应用模块读写，不绑定报文。" :
      o ? "通信类型 "+o.type+(o.unit?" · "+o.unit:"")+" · "+(current.dir==="in"?"应用只读":"应用读写") :
      current.binding ? "原映射不可用，请重新选择。"+title(current.binding) : "选择后自动匹配类型，已绑定的信号不可重复选择。";
    const codes = el("rCodes");
    codes.replaceChildren();
    if (!o || o.type !== "enum" || current.spec.type !== "enum") return;
    o.values.forEach((label,i) => {
      const line = document.createElement("label");
      line.textContent = "原始码 "+i+" · "+label;
      const choice = document.createElement("select");
      choice.className = "select";
      choice.add(new Option("选择应用枚举",""));
      current.spec.values.forEach(v => choice.add(new Option(v,v)));
      choice.value = (current.binding.raw_values || o.values)[i];
      choice.onchange = () => {
        current.binding.raw_values = Array.from(codes.querySelectorAll("select"), s => s.value);
        changed();
      };
      line.append(choice);
      codes.append(line);
    });
  }
  function select(row) {
    current = row;
    $(".rForm").scrollTop = 0;
    list();
    el("rFields").hidden = !row;
    el("rEmpty").hidden = !!row;
    if (!row) return;
    el("rName").value = row.name;
    el("rType").value = row.spec.type;
    el("rDefault").value = row.spec.default;
    el("rValues").value = (row.spec.values || []).join(", ");
    el("rEnum").hidden = row.spec.type !== "enum";
    el("rDir").value = row.dir;
    el("rSearch").value = "";
    mappings();
  }
  function changed() {
    dirty = true;
    note("应用后请保存工程，或直接生成代码。");
    list();
  }
  el("editRte").onclick = () => enqueue(async () => {
    const data = await call("rte_data");
    if (!data || data.error) return showLocalStatus(data?.error || "读取失败",true);
    options = data.options;
    rows = Object.entries(data.model).map(([name,spec]) => {
      const binding = data.bindings.find(b => b.name === name);
      return {name,spec,binding,dir:binding?.direction || "local"};
    });
    dirty = false;
    note("更改仅在应用并保存工程后写入文件。");
    el("rFind").value = el("rFilter").value = "";
    select(rows[0]);
    dialog.showModal();
    el("rList").scrollTop = 0;
  });
  el("rFind").oninput = el("rFilter").onchange = list;
  el("rSearch").oninput = mappings;
  el("rName").oninput = e => { current.name = e.target.value.trim(); changed(); };
  el("rDefault").oninput = e => { current.spec.default = e.target.value.trim(); changed(); };
  el("rValues").oninput = e => {
    current.spec.values = e.target.value.split(/[,，]/).map(s => s.trim());
    mappings();
    changed();
  };
  el("rType").onchange = e => {
    current.spec.type = e.target.value;
    if (current.spec.type === "enum") current.spec.values = target(current)?.values.slice() || [];
    else {
      delete current.spec.values;
      delete current.spec.enum_group;
    }
    if (current.binding) delete current.binding.raw_values;
    select(current);
    changed();
  };
  el("rDir").onchange = e => {
    current.dir = e.target.value;
    current.binding = null;
    el("rSearch").value = "";
    mappings();
    changed();
  };
  el("rTarget").onchange = e => {
    const o = options[e.target.value];
    current.binding = o ? {...o.ref} : null;
    if (o) {
      const spec = current.spec;
      spec.type = o.type;
      if (o.type !== "enum") {
        delete spec.values;
        delete spec.enum_group;
      }
      if (o.ref.direction === "in") delete spec.status;
      else if (!spec.values?.length) spec.values = o.values.slice();
    }
    select(current);
    changed();
  };
  el("rNew").onclick = () => {
    el("rFind").value = el("rFilter").value = "";
    rows.unshift({name:"",spec:{type:"bool",default:"0"},dir:"local"});
    select(rows[0]);
    changed();
    el("rList").scrollTop = 0;
    el("rName").focus();
  };
  el("rDelete").onclick = () => {
    if (current.name && !confirm("删除 "+current.name+" 及其映射？")) return;
    rows.splice(rows.indexOf(current),1);
    select(rows[0]);
    changed();
  };
  dialog.oncancel = e => { e.preventDefault(); el("rCancel").click(); };
  el("rCancel").onclick = () => {
    if (!dirty || confirm("放弃本次编辑？")) dialog.close();
  };
  el("rApply").onclick = () => enqueue(async () => {
    if (!dirty) return dialog.close();
    if (!rows.length) return note("请至少保留一个应用信号。",true);
    const model = Object.create(null), bindings = [];
    for (const r of rows) {
      if (!/^[a-z][a-z0-9_]*$/.test(r.name) || Object.hasOwn(model,r.name)) {
        select(r);
        return note("名称重复或格式错误，请使用小写字母开头的 snake_case。",true);
      }
      if (r.dir !== "local" && !target(r)) {
        select(r);
        return note(r.name+" 缺少有效的 DBC 映射",true);
      }
      model[r.name] = r.spec;
      if (r.binding) bindings.push({...r.binding,name:r.name});
    }
    const reply = await call("apply_rte",model,bindings);
    if (!reply || reply.error) return note(reply?.error || "应用失败",true);
    dialog.close();
    await applyReply(reply);
  });
})();
