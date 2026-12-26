<script setup lang="ts">
import { computed } from "vue";
import {
  Bookmark,
  CodeXml,
  Folder,
  Globe,
  History,
  Layers,
  LayoutGrid,
  PanelsTopLeft,
  Smartphone,
  Star,
  StickyNote,
} from "@lucide/vue";
import VscodeLogo from "./VscodeLogo.vue";
import WincLogo from "./WincLogo.vue";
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
  vscodeRemote: Globe,
  vscodeWorkspace: Layers,
  notes: StickyNote,
  winc: CodeXml,
} as const;

/** Bookmarks own one section; VS Code, notes and Winc each have their own group. */
const bookmarkKeys: NavKey[] = [
  "all",
  "bookmark_bar",
  "other",
  "synced",
  "workspaces_v2",
  "starred",
  "recent",
  "duplicates",
];
const vscodeKeys: NavKey[] = ["vscode", "vscodeRemote", "vscodeWorkspace"];
const notesKeys: NavKey[] = ["notes"];
const wincKeys: NavKey[] = ["winc"];

const pick = (keys: NavKey[]): NavItem[] =>
  keys
    .map((key) => props.items.find((item) => item.key === key))
    .filter((item): item is NavItem => !!item);

const bookmarks = computed(() => pick(bookmarkKeys));
const vscode = computed(() => pick(vscodeKeys));
const notes = computed(() => pick(notesKeys));
const winc = computed(() => pick(wincKeys));
</script>

<template>
  <aside class="sidebar">
    <nav class="nav-list">
      <div class="nav-group">
        <span class="nav-group-label">
          <Bookmark :size="12" :stroke-width="2" />
          书签
        </span>
        <div class="nav-group-items">
          <button
            v-for="item in bookmarks"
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
        <span class="nav-group-label">
          <VscodeLogo :size="12" />
          VSCode
        </span>
        <div class="nav-group-items">
          <button
            v-for="item in vscode"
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

      <div class="nav-group">
        <span class="nav-group-label">
          <StickyNote :size="12" :stroke-width="2" />
          便签
        </span>
        <div class="nav-group-items">
          <button
            v-for="item in notes"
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
        <span class="nav-group-label">
          <WincLogo :size="12" />
          Winc
        </span>
        <div class="nav-group-items">
          <button
            v-for="item in winc"
            :key="item.key"
            class="nav-item"
            :class="{ active: nav === item.key }"
            @click="emit('select', item.key)"
          >
            <span class="nav-icon">
              <WincLogo :size="18" />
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
