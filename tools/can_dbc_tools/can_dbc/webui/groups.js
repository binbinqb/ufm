"use strict";
(() => {
  const el = id => document.getElementById(id);
  const panel = el("groups");
  let catalog, original, members, raw, dirty, files;
  const frameKind = f => f.direction === "rx" ? "rx" : f.period ? "periodic" : "event";
  const groupKind = g => g.direction === "in" ? "rx" : g.on_reject === "drop" ? "event" : "periodic";
  const frame = () => catalog.frames[el("gFrame").value];
  function note(text, bad=false) {
    el("gNote").textContent = text;
    el("gNote").classList.toggle("error", bad);
  }
  function changed() {
    dirty = true;
    files = null;
    el("gPreviewBox").hidden = true;
    note("更改尚未应用。");
  }
  function checkboxes(id, items, selected) {
    const container = el(id);
    container.replaceChildren();
    for (const [value, label] of items) {
      const box = document.createElement("input");
      box.type = "checkbox";
      box.checked = selected.includes(value);
      box.onchange = () => {
        if (box.checked) selected.push(value);
        else selected.splice(selected.indexOf(value), 1);
        changed();
        order();
      };
      const line = document.createElement("label");
      line.append(box, document.createTextNode(label));
      container.append(line);
    }
  }
  function order() {
    el("gOrder").textContent = members.length ? members.join(" → ") : "尚未选择成员。";
  }
  function fields() {
    const kind = el("gKind").value, rows = frame()?.fields || [];
    el("gOwner").hidden = kind === "rx";
    el("gPolicy").textContent = {rx:"只读取同一报文的业务快照，无产品生产者。",
      periodic:"keep_last：校验失败保留上次完整快照；须选齐本帧全部映射成员。",
      event:"drop：仅请求一次，未受理不更新事件记录；须映射并选择全部线字段。"}[kind];
    checkboxes("gMembers", rows.filter(r => r.app).map(r => [r.app, r.app+"  ←  "+r.wire]), members);
    const unbound = rows.filter(r => !r.app).map(r => [r.wire,r.wire]);
    el("gRawBox").hidden = kind !== "periodic" || !unbound.length;
    checkboxes("gRaw", unbound, raw);
    if (kind === "event" && unbound.length)
      el("gPolicy").textContent += " 请先在 RTE 信号中映射："+unbound.map(x => x[0]).join("、");
    order();
  }
  function frames(selected=-1) {
    const list = el("gFrame");
    list.replaceChildren(new Option("选择通道和报文", ""));
    catalog.frames.forEach((f,i) => {
      if (frameKind(f) !== el("gKind").value) return;
      list.add(new Option("CAN"+f.channel+" · "+f.message+(f.direction==="tx" && f.period ? " · "+f.period+" ms" : ""),i));
    });
    list.value = selected < 0 ? "" : String(selected);
    fields();
  }
  function select(name) {
    original = name;
    const g = name === null ? null : catalog.groups[name];
    members = g ? g.members.slice() : [];
    raw = name === null ? [] : (Object.hasOwn(catalog.raw,name) ? catalog.raw[name].slice() : []);
    el("gKind").value = g ? groupKind(g) : "rx";
    el("gSelect").value = name || "";
    el("gName").value = name || "";
    el("gProducer").value = g?.producer || "";
    el("gDelete").disabled = !g;
    frames(g ? catalog.frames.findIndex(f => f.fields.some(r => r.app === members[0])) : -1);
    dirty = false;
    files = null;
    el("gPreviewBox").hidden = true;
    note("");
  }
  function showCode() { el("gCode").textContent = files?.[el("gFile").value] || ""; }

  async function submit(action) {
    const remove = action === "delete", preview = action === "preview";
    if (!remove && !frame()) return note("请选择映射报文。",true);
    const kind = el("gKind").value;
    const spec = {direction:kind === "rx" ? "in" : "out", members:members.slice()};
    if (kind !== "rx") {
      spec.producer = el("gProducer").value.trim();
      spec.on_reject = kind === "periodic" ? "keep_last" : "drop";
    }
    const name = el("gName").value.trim();
    const reply = await call("edit_group",original,name,remove ? null : spec,raw.slice(),preview);
    if (!reply || reply.error) return note(reply?.error || "信号组检查失败",true);
    if (preview) {
      files = reply.files;
      el("gFile").replaceChildren(...Object.keys(files).map(p => new Option(p,p)));
      if (Object.hasOwn(files,"rte/app_signals.h")) el("gFile").value = "rte/app_signals.h";
      showCode();
      el("gPreviewBox").hidden = false;
      el("gPreviewBox").scrollIntoView({block:"nearest"});
      note("映射检查通过。代码来自正式生成器，未写文件。");
    } else {
      panel.close();
      await applyReply(reply);
    }
  }

  el("editGroups").onclick = () => enqueue(async () => {
    const result = await call("group_data");
    if (!result || result.error) return showLocalStatus(result?.error || "读取信号组失败",true);
    if (!result.hasModel) return showLocalStatus("请先在 RTE 信号中建立并应用具名信号模型。",true);
    catalog = result;
    const names = Object.keys(catalog.groups);
    el("gSelect").replaceChildren(new Option("＋ 新建组",""), ...names.map(k => new Option(k,k)));
    select(names[0] || null);
    panel.showModal();
  });
  el("gSelect").onchange = e => {
    if (dirty && !confirm("放弃当前组未应用的编辑？")) e.target.value = original || "";
    else select(e.target.value || null);
  };
  el("gKind").onchange = () => { members=[]; raw=[]; frames(); changed(); };
  el("gFrame").onchange = () => { members=[]; raw=[]; fields(); changed(); };
  el("gName").oninput = el("gProducer").oninput = changed;
  el("gFile").onchange = showCode;
  function request(action) {
    // Lock when clicked (not when dequeued), so a late preview cannot replace newer edits.
    if (panel.inert) return;
    panel.inert = true;
    enqueue(async () => {
      try { await submit(action); }
      finally { panel.inert = false; }
    });
  }
  el("gPreview").onclick = () => request("preview");
  el("gApply").onclick = () => request("apply");
  el("gDelete").onclick = () => {
    if (confirm("从工程草稿中删除组 "+original+" 及其 raw 声明？")) request("delete");
  };
  el("gCancel").onclick = () => { if (!dirty || confirm("放弃本组编辑？")) panel.close(); };
  panel.oncancel = e => { e.preventDefault(); if (!panel.inert) el("gCancel").click(); };
})();
