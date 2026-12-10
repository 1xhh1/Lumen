<script setup lang="ts">
import { withWindow } from "../lib/window";
import ThemeMenu from "./ThemeMenu.vue";

defineProps<{ subtitle: string }>();

const minimize = () => withWindow((win) => void win.minimize());
const toggleMaximize = () => withWindow((win) => void win.toggleMaximize());
const close = () => withWindow((win) => void win.close());
</script>

<template>
  <header class="titlebar" data-tauri-drag-region>
    <div class="titlebar__brand" data-tauri-drag-region>
      <span class="brand-mark">M</span>
      <span>MangoBook</span>
    </div>
    <div class="titlebar__spacer" data-tauri-drag-region />
    <span class="titlebar__subtitle" data-tauri-drag-region>{{ subtitle }}</span>
    <ThemeMenu />
    <div class="winbtns">
      <button class="winbtn" title="最小化" @click="minimize">
        <svg width="10" height="10" viewBox="0 0 10 10" fill="none">
          <path d="M2 5h6" stroke="currentColor" stroke-width="1.1" stroke-linecap="round" />
        </svg>
      </button>
      <button class="winbtn" title="最大化" @click="toggleMaximize">
        <svg width="10" height="10" viewBox="0 0 10 10" fill="none">
          <rect x="2.3" y="2.3" width="5.4" height="5.4" rx="1" stroke="currentColor" stroke-width="1.1" />
        </svg>
      </button>
      <button class="winbtn winbtn--close" title="关闭" @click="close">
        <svg width="10" height="10" viewBox="0 0 10 10" fill="none">
          <path d="M2.4 2.4l5.2 5.2M7.6 2.4L2.4 7.6" stroke="currentColor" stroke-width="1.1" stroke-linecap="round" />
        </svg>
      </button>
    </div>
  </header>
</template>
