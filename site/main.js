(() => {
  "use strict";

  // Theme: explicit saved choice wins; otherwise follow the operating system.
  const themeButton = document.querySelector("[data-theme-toggle]");
  const storageKey = "wjzos-theme";

  function applyTheme(theme) {
    document.documentElement.dataset.theme = theme;
    if (themeButton) {
      const label = theme === "light" ? "切换深色主题" : "切换浅色主题";
      themeButton.setAttribute("aria-label", label);
      const text = themeButton.querySelector(".theme-label");
      if (text) text.textContent = theme === "light" ? "浅色模式" : "深色模式";
    }
  }

  let savedTheme = null;
  try { savedTheme = localStorage.getItem(storageKey); } catch (_) {}
  const initialTheme = savedTheme === "light" || savedTheme === "dark"
    ? savedTheme
    : (window.matchMedia && window.matchMedia("(prefers-color-scheme: light)").matches ? "light" : "dark");
  applyTheme(initialTheme);

  if (themeButton) {
    themeButton.addEventListener("click", () => {
      const next = document.documentElement.dataset.theme === "light" ? "dark" : "light";
      applyTheme(next);
      try { localStorage.setItem(storageKey, next); } catch (_) {}
    });
  }

  // Clipboard with a fallback for browsers without Clipboard API / secure context.
  async function copyText(value) {
    if (navigator.clipboard && window.isSecureContext) {
      await navigator.clipboard.writeText(value);
      return;
    }
    const area = document.createElement("textarea");
    area.value = value;
    area.setAttribute("readonly", "");
    area.style.position = "fixed";
    area.style.opacity = "0";
    document.body.appendChild(area);
    area.select();
    const ok = document.execCommand("copy");
    area.remove();
    if (!ok) throw new Error("Copy failed");
  }

  document.querySelectorAll("[data-copy]").forEach((button) => {
    button.addEventListener("click", async () => {
      const original = button.dataset.copy;
      const label = button.querySelector(".copy-label") || button;
      try {
        await copyText(original);
        button.classList.add("copied");
        if (button.querySelector(".copy-icon")) button.querySelector(".copy-icon").textContent = "✓";
        if (button.querySelector(".copy-label")) label.textContent = "已复制";
        else if (button.childElementCount === 0) button.textContent = "已复制";
        window.setTimeout(() => {
          button.classList.remove("copied");
          if (button.querySelector(".copy-icon")) button.querySelector(".copy-icon").textContent = "▢";
          if (button.querySelector(".copy-label")) label.textContent = "复制";
          else if (button.childElementCount === 0) button.textContent = "复制";
        }, 1400);
      } catch (_) {
        if (button.querySelector(".copy-label")) label.textContent = "复制失败";
        else button.textContent = "复制失败";
      }
    });
  });

  // Tabs: QEMU / UTM. Native buttons retain keyboard accessibility.
  const tabButtons = [...document.querySelectorAll("[data-tab]")];
  const tabPanels = [...document.querySelectorAll("[data-panel]")];

  function activateTab(name, moveFocus) {
    tabButtons.forEach((tab) => {
      const active = tab.dataset.tab === name;
      tab.classList.toggle("is-active", active);
      tab.setAttribute("aria-selected", String(active));
      tab.tabIndex = active ? 0 : -1;
      if (active && moveFocus) tab.focus();
    });
    tabPanels.forEach((panel) => {
      panel.hidden = panel.dataset.panel !== name;
    });
  }

  tabButtons.forEach((tab, index) => {
    tab.addEventListener("click", () => activateTab(tab.dataset.tab, false));
    tab.addEventListener("keydown", (event) => {
      if (event.key !== "ArrowLeft" && event.key !== "ArrowRight" && event.key !== "Home" && event.key !== "End") return;
      event.preventDefault();
      let next = index;
      if (event.key === "ArrowRight") next = (index + 1) % tabButtons.length;
      if (event.key === "ArrowLeft") next = (index - 1 + tabButtons.length) % tabButtons.length;
      if (event.key === "Home") next = 0;
      if (event.key === "End") next = tabButtons.length - 1;
      activateTab(tabButtons[next].dataset.tab, true);
    });
  });
})();
