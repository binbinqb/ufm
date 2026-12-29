const el = id => document.getElementById(id);
let mode = "new";
let plan = null;
let tab = "files";
let revision = 0;
let timer;
let busy = false;

function currentName() {
  return mode === "new" ? el("name").value : el("projects").value;
}

function message(text, error = false) {
  el("status").textContent = text;
  el("status").classList.toggle("error", error);
}

function item(text, label = "", group = false) {
  const row = document.createElement("div");
  row.className = group ? "item group" : "item";
  row.textContent = text;
  if (label) {
    const state = document.createElement("small");
    state.textContent = label;
    if (label === "新建" || label === "更新") state.className = "newfile";
    row.append(state);
  }
  el("tree").append(row);
}

function render() {
  el("files").classList.toggle("selected", tab === "files");
  el("sources").classList.toggle("selected", tab === "sources");
  el("tree").replaceChildren();
  if (!plan) return;
  if (tab === "sources") {
    for (const [title, paths] of Object.entries(plan.groups)) {
      item(title, String(paths.length), true);
      for (const path of paths) item(path);
    }
    return;
  }
  const paths = [...plan.created, ...plan.managed].sort();
  for (const path of paths) {
    let label = "不变";
    if (mode === "new") label = "新建";
    else if (plan.changed.includes(path)) label = "更新";
    item(path, label);
  }
  if (mode === "refresh") item("src/ · board/ · config/", "保留", true);
}

function schedule(delay = 0) {
  clearTimeout(timer);
  revision++;
  plan = null;
  render();
  el("generate").hidden = false;
  el("generate").disabled = true;
  el("keil").hidden = el("folder").hidden = true;
  el("path").textContent = el("sizes").textContent = "—";
  message("正在检查…");
  timer = setTimeout(preview, delay, revision);
}

async function preview(ticket) {
  const name = currentName();
  if (!name) {
    message(mode === "new" ? "请输入工程名称" : "尚无标准工程，请先新建。");
    return;
  }
  try {
    const result = await pywebview.api.preview(name, mode);
    if (ticket !== revision) return;
    if (result.error) return message(result.error, true);
    plan = result;
    el("path").textContent = plan.path;
    el("sizes").textContent = plan.stack + " B / " + plan.heap + " B";
    render();
    const count = plan.created.length + plan.changed.length;
    el("generate").disabled = count === 0;
    el("generate").hidden = count === 0;
    el("folder").hidden = mode === "new";
    el("keil").hidden = count !== 0;
    message(count ? "检查通过，" + count + " 个文件待写入" : "检查通过，工程已是最新");
  } catch (error) {
    if (ticket === revision) message(String(error), true);
  }
}

async function switchMode(next, selected = "") {
  if (busy) return;
  mode = next;
  const creating = mode === "new";
  el("new").classList.toggle("active", creating);
  el("refresh").classList.toggle("active", !creating);
  el("title").textContent = creating ? "新建工程" : "已有工程";
  el("nameLabel").textContent = creating ? "工程名称" : "选择标准工程";
  el("nameLabel").htmlFor = creating ? "name" : "projects";
  el("name").hidden = !creating;
  el("projects").hidden = creating;
  el("hint").textContent = creating ? "字母开头，支持数字和下划线，最多 48 位。" : "只列出本工作区内的标准工程。";
  el("notice").textContent = creating ? "创建后，业务代码和板级文件由你维护。" : "只刷新生成文件，保留源码、配置和调试设置。";
  el("generate").textContent = creating ? "生成工程" : "刷新工程";
  el("generate").disabled = true;
  revision++;
  clearTimeout(timer);
  el("folder").hidden = el("keil").hidden = true;
  const state = await pywebview.api.workspace();
  if (mode !== next) return;
  el("root").textContent = state.path;
  el("projects").replaceChildren();
  for (const name of state.projects) el("projects").add(new Option(name, name));
  if (selected) el("projects").value = selected;
  schedule();
}

async function generate() {
  if (busy || !plan) return;
  const name = currentName();
  busy = true;
  message("正在生成…");
  for (const id of ["generate", "name", "projects", "review"]) el(id).disabled = true;
  try {
    const result = await pywebview.api.generate(name, mode);
    if (result.error) return message(result.error, true);
    busy = false;
    await switchMode("refresh", name);
  } catch (error) {
    message(String(error), true);
  } finally {
    busy = false;
    for (const id of ["name", "projects", "review"]) el(id).disabled = false;
  }
}

async function openResult(kind) {
  const result = await pywebview.api.open_result(currentName(), kind);
  if (result.error) message(result.error, true);
}

window.addEventListener("pywebviewready", () => {
  el("new").onclick = () => switchMode("new");
  el("refresh").onclick = () => switchMode("refresh");
  el("name").oninput = () => schedule(200);
  el("projects").onchange = () => schedule();
  el("review").onclick = () => schedule();
  el("generate").onclick = generate;
  for (const key of ["files", "sources"]) el(key).onclick = () => { tab = key; render(); };
  for (const key of ["folder", "keil"]) el(key).onclick = () => openResult(key);
  switchMode("new").catch(error => message(String(error), true));
});
