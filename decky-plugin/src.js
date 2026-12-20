// HelloCraft - the Decky (Quick Access menu) frontend.
// Plain ES module, loaded as-is by Decky's plugin loader: no build step, no npm.
import { definePlugin, staticClasses, ButtonItem, Field, PanelSection, PanelSectionRow } from "decky-frontend-lib";

const { React, serverAPI } = window;
const h = React.createElement;

const iconSvg = () =>
  h("svg", { viewBox: "0 0 24 24", width: "1em", height: "1em", fill: "currentColor", "aria-hidden": "true" },
    h("path", { d: "M12 2 3 6.5v11L12 22l9-4.5v-11L12 2zm0 2.3 6.3 3.1L12 10.6 5.7 7.4 12 4.3zM5 9.1l6 3v8.1l-6-3V9.1zm8 11.1v-8.1l6-3v8.1l-6 3z" }));

function HelloCraftPanel() {
  const [state, setState] = React.useState({ home: null, appimage: null, game: null, installed: false, version: "" });
  const [busy, setBusy] = React.useState("");
  const [out, setOut] = React.useState("Pick something below.");
  const [ok, setOk] = React.useState(true);

  const refresh = async () => {
    try {
      const r = await serverAPI.callPluginMethod("status", {});
      if (r && r.result) setState(r.result);
    } catch (e) {
      setOut("cannot reach the plugin backend: " + e);
      setOk(false);
    }
  };
  React.useEffect(() => { refresh(); }, []);

  const run = async (method, label) => {
    if (busy) return;
    setBusy(label);
    setOut(label + "...");
    try {
      const r = await serverAPI.callPluginMethod(method, {});
      const res = r && r.result ? r.result : { ok: false, text: "no answer from the backend" };
      setOk(!!res.ok);
      setOut(res.text || (res.ok ? "done" : "failed"));
    } catch (e) {
      setOk(false);
      setOut(label + " failed: " + e);
    }
    setBusy("");
    refresh();
  };

  const line = (text, colour) => h("div", { style: { color: colour || "#8aa0b4", fontSize: "0.85em", lineHeight: "1.35em" } }, text);

  return h(PanelSection, { title: "HelloCraft", icon: iconSvg() },
    h(PanelSectionRow, null,
      h(Field, { bottomSeparator: "none", label: state.version ? "HelloCraft " + state.version : "HelloCraft" },
        line(state.home ? "files: " + state.home : "files not found - unpack the AppImage into ~/.local/share/hellocraft"),
        line(state.game ? "Hello Neighbor: found" : "Hello Neighbor: not found", state.game ? "#7ee787" : "#f2cc60"),
        line(state.installed ? "mod installed" : "mod not installed", state.installed ? "#7ee787" : "#f2cc60"))),

    h(PanelSectionRow, null,
      h(ButtonItem, { layout: "below", bottomSeparator: "standard", disabled: !!busy, onClick: () => run("install", "Installing") }, "Install")),
    h(PanelSectionRow, null,
      h(ButtonItem, { layout: "below", bottomSeparator: "standard", disabled: !!busy, onClick: () => run("play", "Starting") }, "Play")),
    h(PanelSectionRow, null,
      h(ButtonItem, { layout: "below", bottomSeparator: "standard", disabled: !!busy, onClick: () => run("verify", "Verifying") }, "Verify")),
    h(PanelSectionRow, null,
      h(ButtonItem, { layout: "below", bottomSeparator: "standard", disabled: !!busy, onClick: () => run("doctor", "Doctor") }, "Doctor")),
    h(PanelSectionRow, null,
      h(ButtonItem, { layout: "below", bottomSeparator: "standard", disabled: !!busy, onClick: () => run("uninstall", "Uninstalling") }, "Uninstall")),

    h(PanelSectionRow, null,
      h(Field, { bottomSeparator: "none", label: busy ? "working: " + busy : "last result" },
        h("div", {
          style: {
            whiteSpace: "pre-wrap",
            fontSize: "0.8em",
            lineHeight: "1.3em",
            maxHeight: "14em",
            overflowY: "auto",
            color: ok ? "#c9d6e2" : "#ff9c92",
          },
        }, out))));
}

export default definePlugin(() => ({
  title: h("div", { className: staticClasses.Title }, "HelloCraft"),
  content: h(HelloCraftPanel, null),
  icon: iconSvg(),
}));
