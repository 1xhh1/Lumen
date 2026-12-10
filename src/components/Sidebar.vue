<script setup lang="ts">
import { computed } from "vue";
import {
  Bookmark,
  CodeXml,
  Folder,
  History,
  Layers,
  LayoutGrid,
  PanelsTopLeft,
  Smartphone,
  Star,
} from "@lucide/vue";
import VscodeLogo from "./VscodeLogo.vue";
import type { NavKey } from "../lib/types";

interface NavItem {
  key: NavKey;
  label: string;
  count: number;
}

const props = defineProps<{
  nav: NavKey;
  items: NavItem[];
  source: string;
  profileCount: number;
}>();

const emit = defineEmits<{ select: [key: NavKey]; openFolder: [] }>();

const ICONS = {
  all: LayoutGrid,
  bookmark_bar: Bookmark,
  other: Folder,
  synced: Smartphone,
  workspaces_v2: PanelsTopLeft,
  starred: Star,
  recent: History,
  duplicates: Layers,
  vscode: CodeXml,
} as const;

const libraryKeys: NavKey[] = ["all", "bookmark_bar", "other", "synced", "workspaces_v2"];
const mineKeys: NavKey[] = ["starred", "recent", "duplicates"];
const toolKeys: NavKey[] = ["vscode"];

const library = computed(() =>
  libraryKeys
    .map((key) => props.items.find((item) => item.key === key))
    .filter((item): item is NavItem => !!item),
);
const mine = computed(() =>
  mineKeys
    .map((key) => props.items.find((item) => item.key === key))
    .filter((item): item is NavItem => !!item),
);
const tools = computed(() =>
  toolKeys
    .map((key) => props.items.find((item) => item.key === key))
    .filter((item): item is NavItem => !!item),
);
</script>

<template>
  <aside class="sidebar">
    <nav class="nav-list">
      <div class="nav-group">
        <span class="nav-group-label">书签库</span>
        <div class="nav-group-items">
          <button
            v-for="item in library"
            :key="item.key"
            class="nav-item"
            :class="{ active: nav === item.key }"
            @click="emit('select', item.key)"
          >
            <span class="nav-icon">
              <component :is="ICONS[item.key]" :size="19" :stroke-width="1.8" />
            </span>
            <span class="nav-label">{{ item.label }}</span>
            <span class="nav-count">{{ item.count }}</span>
          </button>
        </div>
      </div>

      <div class="nav-group">
        <span class="nav-group-label">我的</span>
        <div class="nav-group-items">
          <button
            v-for="item in mine"
            :key="item.key"
            class="nav-item"
            :class="{ active: nav === item.key }"
            @click="emit('select', item.key)"
          >
            <span class="nav-icon">
              <component :is="ICONS[item.key]" :size="19" :stroke-width="1.8" />
            </span>
            <span class="nav-label">{{ item.label }}</span>
            <span class="nav-count">{{ item.count }}</span>
          </button>
        </div>
      </div>
      <div class="nav-group">
        <span class="nav-group-label">工具</span>
        <div class="nav-group-items">
          <button
            v-for="item in tools"
            :key="item.key"
            class="nav-item"
            :class="{ active: nav === item.key }"
            @click="emit('select', item.key)"
          >
            <span class="nav-icon">
              <VscodeLogo v-if="item.key === 'vscode'" :size="18" />
              <component :is="ICONS[item.key]" v-else :size="19" :stroke-width="1.8" />
            </span>
            <span class="nav-label">{{ item.label }}</span>
            <span class="nav-count">{{ item.count }}</span>
          </button>
        </div>
      </div>
    </nav>

    <div class="sidebar__footer">
      <div class="source-note" :title="source">Edge · {{ profileCount }} 个配置文件</div>
      <button class="linkbtn" @click="emit('openFolder')">打开书签目录</button>
    </div>
  </aside>
</template>
