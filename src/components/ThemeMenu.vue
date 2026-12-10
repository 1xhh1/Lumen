<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, type Component } from "vue";
import { Check, Monitor, Moon, Palette as PaletteIcon, Sun } from "@lucide/vue";
import { applyTheme, readTheme, saveTheme, type Mode, type Palette } from "../lib/theme";
import { DEFAULT_JIRA_BASE, jiraBase, setJiraBase } from "../lib/detect";

const open = ref(false);
const state = ref(readTheme());

const AUTO_HIDE_KEY = "lumen.autoHide";
const autoHide = ref(localStorage.getItem(AUTO_HIDE_KEY) !== "0");
const jiraField = ref(localStorage.getItem("lumen.jiraBase") ?? DEFAULT_JIRA_BASE);

function toggleAutoHide() {
  autoHide.value = !autoHide.value;
  localStorage.setItem(AUTO_HIDE_KEY, autoHide.value ? "1" : "0");
}

function applyJiraBase() {
  setJiraBase(jiraField.value);
  jiraField.value = jiraBase();
}

const palettes: Array<{ id: Palette; label: string }> = [
  { id: "mango", label: "芒果" },
  { id: "warm-gray", label: "暖灰" },
];

const modes: Array<{ id: Mode; label: string; icon: Component }> = [
  { id: "light", label: "浅色", icon: Sun },
  { id: "dark", label: "深色", icon: Moon },
  { id: "system", label: "跟随系统", icon: Monitor },
];

const currentMode = computed(() => modes.find((mode) => mode.id === state.value.mode));

function pickPalette(palette: Palette) {
  state.value = { ...state.value, palette };
  saveTheme(state.value);
}

function pickMode(mode: Mode) {
  state.value = { ...state.value, mode };
  saveTheme(state.value);
}

function onKeydown(event: KeyboardEvent) {
  if (event.key === "Escape" && open.value) {
    event.preventDefault();
    event.stopPropagation();
    open.value = false;
  }
}

onMounted(() => {
  applyTheme(state.value);
  window.addEventListener("keydown", onKeydown, true);
});

onBeforeUnmount(() => window.removeEventListener("keydown", onKeydown, true));
</script>

<template>
  <div class="theme">
    <button class="winbtn theme__trigger" title="外观与配色" @click="open = !open">
      <PaletteIcon :size="14" :stroke-width="1.8" />
    </button>

    <template v-if="open">
      <div class="theme__scrim" @click="open = false" />
      <div class="theme__panel" @click.stop>
        <div class="theme__title">配色主题</div>
        <div class="theme__palettes">
          <button
            v-for="item in palettes"
            :key="item.id"
            class="swatch"
            :class="[`swatch--${item.id}`, { 'is-active': state.palette === item.id }]"
            @click="pickPalette(item.id)"
          >
            <span class="swatch__preview">
              <span class="swatch__side" />
              <span class="swatch__main">
                <span class="swatch__line" />
                <span class="swatch__line swatch__line--short" />
              </span>
            </span>
            <span class="swatch__label">
              {{ item.label }}
              <Check v-if="state.palette === item.id" :size="12" :stroke-width="2.4" />
            </span>
          </button>
        </div>

        <div class="theme__title">外观</div>
        <div class="theme__modes">
          <button
            v-for="mode in modes"
            :key="mode.id"
            class="mode"
            :class="{ 'is-active': state.mode === mode.id }"
            :title="currentMode?.label"
            @click="pickMode(mode.id)"
          >
            <component :is="mode.icon" :size="14" :stroke-width="1.8" />
            <span>{{ mode.label }}</span>
          </button>
        </div>

        <div class="theme__title theme__title--spaced">启动器</div>
        <label class="switchrow" title="唤起后用快捷键打开任何东西，窗口自动收起">
          <input type="checkbox" :checked="autoHide" @change="toggleAutoHide" />
          <span class="switchrow__box" />
          <span class="switchrow__label">选中后自动收起窗口</span>
        </label>
        <label class="fieldrow">
          <span class="fieldrow__label">Jira 地址</span>
          <input
            v-model="jiraField"
            class="fieldrow__input"
            spellcheck="false"
            placeholder="http://jira/browse/"
            @change="applyJiraBase"
            @keydown.enter.stop="applyJiraBase"
          />
        </label>
        <div class="hintrow">热键 <kbd>Ctrl</kbd><kbd>Alt</kbd><kbd>Space</kbd> 随时唤起</div>
      </div>
    </template>
  </div>
</template>
