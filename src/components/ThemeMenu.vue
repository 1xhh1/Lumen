<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, type Component } from "vue";
import { Check, Monitor, Moon, Palette as PaletteIcon, Sun } from "@lucide/vue";
import { applyTheme, readTheme, saveTheme, type Mode, type Palette } from "../lib/theme";

const open = ref(false);
const state = ref(readTheme());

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
      </div>
    </template>
  </div>
</template>
