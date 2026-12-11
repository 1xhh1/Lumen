<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from "vue";
import {
  Copy,
  ExternalLink,
  FolderPlus,
  Loader2,
  RefreshCw,
  SquareArrowOutUpRight,
  Star,
} from "@lucide/vue";
import {
  createBookmark,
  createFolder,
  edgeRunning,
  edgeTabs,
  openBookmark,
  type EdgeTabs,
  type FolderOption,
  type MutateResult,
  type TabInfo,
} from "../lib/api";

/**
 * Every tab open in Edge, shown as a first-class sidebar section. Selecting a
 * tab reveals its actions; double-click or "打开" jumps right to the page.
 */
const props = defineProps<{
  folders: FolderOption[];
  profile: string;
}>();

const emit = defineEmits<{ notify: [message: string]; refresh: []; toggle: []; count: [count: number] }>();

const info = ref<EdgeTabs | null>(null);
const loading = ref(false);
const adding = ref(false);
const edgeUp = ref(false);
const selected = ref(0);
const query = ref("");
const target = ref<string>("收藏夹栏");
const createMode = ref(false);
const newFolder = ref("");

let retryTimer: number | undefined;
let lastScan = 0;
/** Reading tabs spawns PowerShell and copies the history DB; don't do it on
 *  every window focus, only when the data can actually be stale. */
const MIN_RESCAN_MS = 20_000;

const tabs = computed<TabInfo[]>(() => info.value?.tabs ?? []);

const filteredTabs = computed<TabInfo[]>(() => {
  const term = query.value.trim().toLowerCase();
  if (!term) return tabs.value;
  return tabs.value.filter(
    (tab) =>
      tab.title.toLowerCase().includes(term) ||
      tab.url.toLowerCase().includes(term) ||
      hostOf(tab.url).includes(term),
  );
});

const currentTab = computed<TabInfo | undefined>(() => filteredTabs.value[selected.value]);

const folderLabels = computed(() => props.folders.map((folder) => folder.label));

/** Keep the save target valid when folders are renamed or removed. */
watch(folderLabels, (list) => {
  if (!list.includes(target.value)) target.value = list.includes("收藏夹栏") ? "收藏夹栏" : list[0] ?? "收藏夹栏";
});

const failureHint = computed(() => {
  switch (info.value?.reason) {
    case "no-edge-window":
      return "Edge 未运行";
    case "no-tabs":
      return "没有读到标签页，请确认浏览器窗口未最小化";
    case "helper-failed":
      return "读取脚本未能启动，点刷新重试";
    default:
      return "读取失败，点右侧刷新重试";
  }
});

function onQuery() {
  selected.value = 0;
}

function hostOf(url: string): string {
  try {
    return new URL(url).hostname.replace(/^www\./, "");
  } catch {
    return "";
  }
}

function badgeOf(tab: TabInfo): string {
  return (tab.title.trim()[0] ?? "?").toUpperCase();
}

function badgeHue(tab: TabInfo): string {
  const seed = hostOf(tab.url) || tab.title;
  let hash = 0;
  for (const char of seed) hash = (hash * 31 + char.charCodeAt(0)) % 360;
  return String(hash);
}

async function refresh(force = false) {
  if (loading.value) return;
  if (!force && Date.now() - lastScan < MIN_RESCAN_MS) return;
  lastScan = Date.now();
  loading.value = true;
  window.clearTimeout(retryTimer);
  try {
    edgeUp.value = await edgeRunning();
    info.value = edgeUp.value ? await edgeTabs() : null;
    emit("count", tabs.value.length);
    if (selected.value >= filteredTabs.value.length) selected.value = 0;
    // First call after browser start often races Chromium's accessibility tree.
    if (edgeUp.value && info.value && !info.value.ok && info.value.reason !== "no-edge-window") {
      retryTimer = window.setTimeout(() => void refresh(), 1200);
    }
  } catch (err) {
    info.value = { ok: false, reason: String(err), tabs: [], profileLabel: "" };
    emit("count", 0);
  } finally {
    loading.value = false;
  }
}

async function openSelected() {
  const tab = currentTab.value;
  if (!tab) return;
  if (!tab.url) {
    emit("notify", "这个标签页没匹配到地址，请打开它一次后刷新");
    return;
  }
  try {
    await openBookmark(tab.url, props.profile, "edge");
    emit("toggle");
  } catch (err) {
    emit("notify", String(err));
  }
}

async function copyLink() {
  const url = currentTab.value?.url;
  if (!url) {
    emit("notify", "这个标签页没匹配到地址，请打开它一次后刷新");
    return;
  }
  try {
    await navigator.clipboard.writeText(url);
    emit("notify", "链接已复制");
  } catch {
    emit("notify", "复制失败");
  }
}

function partsOf(label: string): string[] {
  return props.folders.find((folder) => folder.label === label)?.parts ?? ["收藏夹栏"];
}

async function save() {
  const tab = currentTab.value;
  if (!tab?.url || adding.value) return;
  adding.value = true;
  try {
    let parts = partsOf(target.value);
    if (createMode.value) {
      const name = newFolder.value.trim();
      if (!name) {
        emit("notify", "请填写新文件夹名称");
        return;
      }
      const folder = await createFolder(props.profile, parts, name);
      if (!folder.ok) {
        emit("notify", folder.message);
        return;
      }
      parts = [...parts, name];
      newFolder.value = "";
      createMode.value = false;
    }
    const result: MutateResult = await createBookmark(
      props.profile,
      parts,
      tab.url,
      tab.title.trim() || tab.url,
    );
    emit("notify", result.message);
    if (result.verified) emit("refresh");
  } catch (err) {
    emit("notify", String(err));
  } finally {
    adding.value = false;
  }
}

function onKeydown(event: KeyboardEvent) {
  const list = filteredTabs.value;
  if (!list.length) return;
  if (event.key === "ArrowDown") {
    event.preventDefault();
    selected.value = Math.min(selected.value + 1, list.length - 1);
    return;
  }
  if (event.key === "ArrowUp") {
    event.preventDefault();
    selected.value = Math.max(selected.value - 1, 0);
  }
}

function onFocus() {
  void refresh(false);
}

onMounted(() => {
  void refresh();
  window.addEventListener("focus", onFocus);
});

onBeforeUnmount(() => {
  window.removeEventListener("focus", onFocus);
  window.clearTimeout(retryTimer);
});
</script>

<template>
  <div class="tabs">
    <div class="tabs__head">
      <span class="tabs__count">
        <template v-if="tabs.length">Edge 打开的页面 · {{ tabs.length }} 个<template v-if="query.trim()"> · 匹配 {{ filteredTabs.length }}</template></template>
        <template v-else>{{ loading ? "读取 Edge 标签页…" : failureHint }}</template>
      </span>
      <button class="btn" :disabled="loading" title="重新读取标签页" @click="refresh(true)">
        <RefreshCw :size="13" :class="{ spin: loading }" />
      </button>
    </div>

    <div class="search search--compact">
      <span class="search__icon">
        <svg width="15" height="15" viewBox="0 0 16 16" fill="none">
          <circle cx="7.2" cy="7.2" r="4.4" stroke="currentColor" stroke-width="1.3" />
          <path d="M10.6 10.6L13.4 13.4" stroke="currentColor" stroke-width="1.3" stroke-linecap="round" />
        </svg>
      </span>
      <input
        v-model="query"
        type="text"
        spellcheck="false"
        placeholder="在打开的标签页里过滤标题或网址…"
        @input="onQuery"
      />
      <button v-if="query" class="search__clear" title="清空" @click="query = ''">✕</button>
    </div>

    <div class="tablist" @keydown="onKeydown">
      <button
        v-for="(tab, index) in filteredTabs"
        :key="`${tab.window}-${index}-${tab.title}`"
        class="tabcard"
        :class="{ 'is-picked': index === selected }"
        @click="selected = index"
        @dblclick="selected = index; openSelected()"
      >
        <span class="tabcard__badge" :style="{ '--badge-hue': badgeHue(tab) }">{{ badgeOf(tab) }}</span>
        <span class="tabcard__main">
          <span class="tabcard__title" :title="tab.title">{{ tab.title }}</span>
          <span class="tabcard__url">
            <template v-if="tab.url">
              <b>{{ hostOf(tab.url) }}</b><span class="tabcard__rest">{{ tab.url.replace(/^[a-z]+:\/\/[^/]+/i, "") }}</span>
            </template>
            <template v-else>未匹配到地址（打开该标签页后刷新）</template>
          </span>
        </span>
        <span v-if="tab.active" class="tabcard__active">当前</span>
        <span class="tabcard__actions">
          <button class="iconbtn" title="打开这个页面" @click.stop="selected = index; openSelected()">
            <SquareArrowOutUpRight :size="13" />
          </button>
          <button class="iconbtn" title="复制链接" @click.stop="selected = index; copyLink()">
            <Copy :size="13" />
          </button>
          <button class="iconbtn" :disabled="!tab.url" title="收藏到 Edge 书签" @click.stop="selected = index; save()">
            <Star :size="13" />
          </button>
        </span>
      </button>
    </div>

    <div v-if="tabs.length" class="tabs__actions">
      <label class="now__folder" title="收藏到哪个文件夹">
        <select v-model="target" :disabled="createMode">
          <option v-for="folder in folders" :key="folder.label" :value="folder.label">
            {{ folder.label }}
          </option>
        </select>
      </label>
      <button class="btn" :class="{ 'is-on': createMode }" title="先新建一个文件夹再收藏" @click="createMode = !createMode">
        <FolderPlus :size="13" />
      </button>
      <input
        v-if="createMode"
        v-model="newFolder"
        class="tabs__newfolder"
        type="text"
        spellcheck="false"
        placeholder="新文件夹名称"
      />
      <button
        class="btn btn--primary"
        :disabled="adding || !currentTab?.url"
        title="写入 Edge 书签文件（会先自动备份）"
        @click="save"
      >
        <Loader2 v-if="adding" :size="13" class="spin" />
        <Star v-else :size="13" :stroke-width="2" />
        收藏到 Edge
      </button>
      <button class="btn" :disabled="!currentTab" title="打开选中的标签页" @click="openSelected">
        <ExternalLink :size="13" />
      </button>
    </div>
  </div>
</template>
