// node --test daemon/tests/local_ha_test.js
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const vm = require("node:vm");
const { spawnSync } = require("node:child_process");

const source = name => fs.readFileSync(path.join(__dirname, "..", name), "utf8");
const app = source("web_ui/app.js");
const local = app.slice(app.indexOf("let localHaTimer;"), app.indexOf("async function loadHome()"));
const html = source("web_ui/index.html");
const installed = { state: "running", managed: true, installedVersion: "2026.12.3",
  installerAvailable: true, canUninstall: true, autostart: true };

function panel(api, approve = () => true) {
  const ui = {};
  for (const [, id, action] of html.matchAll(/id="(haLocal\w+)"(?: data-action="(\w+)")?/g)) {
    ui[id] = {dataset: {action}, addEventListener(event, fn) { this[event] = fn; }};
  }
  const methods = vm.runInNewContext(local + "\n({displayLocalHa,loadLocalHa})", {
    URL, location: {href: "http://station:8080/"}, $: id => ui[id], api, confirm: approve,
    setTimeout: () => 1, clearTimeout() {}, showToast: msg => assert.fail(msg)
  });
  return {ui, render: methods.displayLocalHa, load: methods.loadLocalHa,
    click: name => ui[name].click({currentTarget: ui[name]})};
}

test("HA maintenance targets the local instance only and respects pending jobs", () => {
  const {ui, render} = panel(assert.fail);
  const remove = ui.haLocalUninstall, reinstall = ui.haLocalReinstall;
  for (const data of [{state: "not_installed"}, {...installed, managed: false}]) {
    render(data);
    assert.ok(remove.hidden && reinstall.hidden);
  }
  render(installed);
  assert.ok(!remove.hidden && !reinstall.hidden && !remove.disabled && !reinstall.disabled);
  for (const operation of ["reinstalling", "uninstalling", "switching", "rolling_back"]) {
    render({...installed, operation});
    assert.ok(remove.disabled && reinstall.disabled && ui.haLocalAction.disabled);
  }
  render({...installed, managed: false, state: "stopped", installerAvailable: false});
  assert.ok(!remove.hidden && !remove.disabled && reinstall.hidden);
  render({...installed, state: "not_installed", managed: false});
  assert.ok(ui.haLocalAction.hidden && ui.haLocalUpdate.hidden && !reinstall.hidden);
  render({...installed, state: "starting"});
  assert.equal(ui.haLocalAction.dataset.action, "stop");
  assert.ok(!ui.haLocalAction.disabled && remove.disabled && reinstall.disabled);
  render({state: "not_installed", installerAvailable: true, configSaved: true, removalPending: true, canUninstall: true});
  assert.ok(!remove.hidden && ui.haLocalAction.hidden);
  assert.match(remove.textContent, /Завершить/);
  render({state: "not_installed", installerAvailable: true, configSaved: true});
  assert.equal(ui.haLocalAction.dataset.action, "install");
  assert.match(ui.haLocalStatus.textContent, /сохранены/);
});

for (const action of ["reinstall", "uninstall"]) {
  test("HA " + action + " requires confirmation and ignores outdated status", async () => {
    let confirmed = false, calls = 0, release;
    const pending = new Promise(resolve => { release = resolve; });
    const ui = panel(async (url, method, data) => {
      assert.equal(url, "/api/ha/local");
      if (!method) return pending;
      assert.equal(method, "POST");
      assert.deepEqual({...data}, {action, confirm: true});
      ++calls;
      return {...installed, operation: action + "ing"};
    }, text => { assert.match(text, /история/); return confirmed; });
    ui.render(installed);
    const name = action === "reinstall" ? "haLocalReinstall" : "haLocalUninstall";
    await ui.click(name);
    assert.equal(calls, 0);
    confirmed = true;
    const earlier = ui.load();
    await Promise.all([ui.click(name), ui.click(name)]);
    release(installed);
    await earlier;
    assert.equal(calls, 1);
    assert.ok(ui.ui.haLocalReinstall.disabled && ui.ui.haLocalUninstall.disabled);
  });
}

// Exercise the exact image/config transaction on synthetic data. Never use
// the station's absolute directory or interpolate an external path into sh.
const manager = source("src/net/local_home_assistant.cpp").replaceAll("\r", "");
const sh = process.platform === "win32" ? path.join(process.env.ProgramFiles, "Git/usr/bin/bash.exe") : "/bin/sh";
function fixture(t) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "openstation-ha-test-"));
  t.after(() => fs.rmSync(root, {recursive: true, force: true}));
  const write = (name, value) => {
    const file = path.join(root, name);
    fs.mkdirSync(path.dirname(file), {recursive: true});
    fs.writeFileSync(file, value);
  };
  const read = name => fs.readFileSync(path.join(root, name), "utf8");
  const exists = name => fs.existsSync(path.join(root, name));
  const run = (name, success = true) => {
    const block = manager.split('constexpr char k' + name + '[] = R"SH(')[1].split(')SH";')[0];
    const command = block.replace("cd /data/local/tmp/openstation-home-assistant", "test -e .sandbox");
    assert.notEqual(command, block);
    assert.doesNotMatch(command, /\/data\/|(^|\s)cd\s/);
    const result = spawnSync(sh, ["-c", "PATH=/usr/bin:/bin\n" + command], {cwd: root, encoding: "utf8"});
    assert.ifError(result.error);
    assert.equal(result.status === 0, success, result.stderr);
  };
  write(".sandbox", "");
  write("runtime/release.json", '{"version":"2026.12.3"}');
  write("runtime/image", "old");
  write("ha-config/.storage/auth", "owner");
  write("ha-config/history.db", "history");
  write("other/image", "unrelated");
  return {run, write, read, exists};
}

test("HA uninstall keeps data, rollback restores the config and fresh install reuses it", t => {
  const {run, read, write, exists} = fixture(t);
  run("Uninstall");
  assert.ok(!exists("runtime"));
  assert.equal(JSON.parse(read("saved-release.json")).version, "2026.12.3");
  run("Recover");
  write("runtime.next/image", "bad");
  run("Switch");
  write("ha-config/history.db", "migrated");
  run("Recover");
  assert.equal(read("ha-config/history.db"), "history");
  assert.ok(!exists("runtime/image") && exists("saved-release.json"));
  write("runtime.next/image", "working");
  run("Switch");
  run("Commit");
  assert.ok(!exists("saved-release.json"));
  assert.equal(read("runtime/image"), "working");
  assert.equal(read("ha-config/.storage/auth"), "owner");
  assert.equal(read("ha-config/history.db"), "history");
  assert.equal(read("other/image"), "unrelated");
});

test("HA reinstall can roll back a same-version replacement and blocks removal during recovery", t => {
  const {run, read, write, exists} = fixture(t);
  write("runtime.next/release.json", read("runtime/release.json"));
  write("runtime.next/image", "bad");
  run("Switch");
  assert.equal(read("runtime/image"), "bad");
  run("Uninstall", false);
  write("ha-config/.storage/auth", "migrated");
  run("Recover");
  assert.equal(read("runtime/image"), "old");
  assert.equal(read("ha-config/.storage/auth"), "owner");
  assert.ok(!exists("runtime.previous") && !exists("ha-config.snapshot"));
});

test("HA uninstall can finish interrupted cleanup without touching config", t => {
  const {run, write, exists, read} = fixture(t);
  run("Uninstall");
  write("runtime.removing/image", "partial");
  run("Recover");
  assert.ok(exists("runtime.removing"));
  run("Uninstall");
  assert.ok(!exists("runtime.removing"));
  assert.equal(read("ha-config/.storage/auth"), "owner");
  run("Uninstall", false);
});

test("HA uninstall refuses an unrecognized runtime", t => {
  const {run, write, read} = fixture(t);
  run("Uninstall");
  write("runtime/file", "foreign");
  run("Uninstall", false);
  assert.equal(read("runtime/file"), "foreign");
  assert.equal(read("ha-config/history.db"), "history");
});
