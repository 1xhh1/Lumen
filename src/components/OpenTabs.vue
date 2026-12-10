<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref } from "vue";
import {
  ChevronDown,
  ChevronRight,
  Copy,
  Loader2,
  RefreshCw,
  Star,
} from "@lucide/vue";
import {
  addBookmark,
  edgeRunning,
  edgeTabs,
  type EdgeTabs,
  type FolderOption,
  type TabInfo,
} from "../lib/api";

const props = defineProps<{
  folders: FolderOption[];
  profile: string;
}>();

const emit = defineEmits<{ notify: [message: string]; refresh: [] }>();

const info = ref<EdgeTabs | null>(null);
const loading = ref(false);
const adding = ref(false);
const edgeUp = ref(false);
const opened = ref(true);
const selected = ref(0);
const target = ref<string>("收藏夹栏");

let retryTimer: number | undefined;
let lastScan = 0;
/** Reading tabs spawns PowerShell and copies the history DB; don't do it on
 *  every window focus, only when the data can actually be stale. */
const MIN_RESCAN_MS = 20_000;

const tabs = computed<TabInfo[]>(() => info.value?.tabs ?? []);
const currentTab = computed<TabInfo | undefined>(() => tabs.value[selected.value]);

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

async function refresh(force = false) {
  if (loading.value) return;
  if (!force && Date.now() - lastScan < MIN_RESCAN_MS) return;
  lastScan = Date.now();
  loading.value = true;
  window.clearTimeout(retryTimer);
  try {
    edgeUp.value = await edgeRunning();
    info.value = edgeUp.value ? await edgeTabs() : null;
    selected.value = 0;
    // First call after browser start often races Chromium's accessibility tree.
    if (edgeUp.value && info.value && !info.value.ok && info.value.reason !== "no-edge-window") {
      retryTimer = window.setTimeout(() => void refresh(), 1200);
    }
  } catch (err) {
    info.value = { ok: false, reason: String(err), tabs: [], profileLabel: "" };
  } finally {
    loading.value = false;
  }
}

async function save() {
  const tab = currentTab.value;
  if (!tab?.url || adding.value) return;
  adding.value = true;
  try {
    const parts = props.folders.find((folder) => folder.label === target.value)?.parts ?? [
      "收藏夹栏",
    ];
    const result = await addBookmark(tab.url, tab.title, parts, props.profile);
    emit("notify", result.message);
    if (result.verified) emit("refresh");
  } catch (err) {
    emit("notify", String(err));
  } finally {
    adding.value = false;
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
  <section class="now" :class="{ 'is-idle': tabs.length === 0 }">
    <div class="now__head">
      <button class="now__toggle" :title="opened ? '收起标签页' : '展开标签页'" @click="opened = !opened">
        <ChevronDown v-if="opened" :size="13" />
        <ChevronRight v-else :size="13" />
      </button>
      <span class="now__count">
        <template v-if="tabs.length">Edge 打开的页面 · {{ tabs.length }} 个</template>
        <template v-else>{{ loading ? "读取 Edge 标签页…" : failureHint }}</template>
      </span>
      <span class="now__spacer" />
      <button class="btn" :disabled="loading" title="重新读取标签页" @click="refresh(true)">
        <RefreshCw :size="13" :class="{ spin: loading }" />
      </button>
    </div>

    <div v-if="opened && tabs.length" class="now__list">
      <button
        v-for="(tab, index) in tabs"
        :key="`${tab.window}-${index}-${tab.title}`"
        class="tabrow"
        :class="{ 'is-picked': index === selected }"
        @click="selected = index"
        @dblclick="selected = index; save()"
      >
        <span class="now__badge">{{ badgeOf(tab) }}</span>
        <span class="tabrow__main">
          <span class="tabrow__title" :title="tab.title">{{ tab.title }}</span>
          <span class="tabrow__url">
            <template v-if="tab.url">{{ hostOf(tab.url) }}<span class="now__rest">{{ tab.url.replace(/^[a-z]+:\/\/[^/]+/i, "") }}</span></template>
            <template v-else>未匹配到地址（刷新后再试）</template>
          </span>
        </span>
        <span v-if="tab.active" class="tabrow__active">当前</span>
      </button>
    </div>

    <div v-if="tabs.length" class="now__actions">
      <label class="now__folder" title="收藏到哪个文件夹">
        <select v-model="target">
          <option v-for="folder in folders" :key="folder.label" :value="folder.label">
            {{ folder.label }}
          </option>
        </select>
      </label>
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
      <button class="btn" title="复制选中标签页的链接" @click="copyLink">
        <Copy :size="13" />
      </button>
    </div>
  </section>
</template>
