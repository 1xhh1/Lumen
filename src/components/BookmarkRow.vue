<script setup lang="ts">
import { computed } from "vue";
import { FolderInput, Pencil, Trash2 } from "@lucide/vue";
import type { Bookmark } from "../lib/types";

const props = defineProps<{
  bookmark: Bookmark;
  titleMatches: number[];
  pathMatches: number[];
  starred: boolean;
  selected: boolean;
  showProfile: boolean;
  depth: number;
}>();

const emit = defineEmits<{
  open: [];
  star: [];
  edit: [];
  move: [];
  delete: [];
}>();

interface Segment {
  text: string;
  hit: boolean;
}

function toSegments(text: string, indices: number[]): Segment[] {
  if (!indices.length) return [{ text, hit: false }];
  const set = new Set(indices);
  const out: Segment[] = [];
  let buffer = "";
  let current = set.has(0);
  for (let i = 0; i < text.length; i++) {
    const hit = set.has(i);
    if (i === 0) {
      buffer = text[0];
      current = hit;
    } else if (hit === current) {
      buffer += text[i];
    } else {
      out.push({ text: buffer, hit: current });
      buffer = text[i];
      current = hit;
    }
  }
  if (buffer) out.push({ text: buffer, hit: current });
  return out;
}

const titleSegments = computed(() => toSegments(props.bookmark.title, props.titleMatches));

// Highlight the folder path while keeping " / " separators visible.
const pathSegments = computed(() => {
  const chunks = props.bookmark.path.split(" / ");
  const out: Array<{ text: string; hit: boolean; sep: boolean }> = [];
  let offset = 0;
  chunks.forEach((chunk, index) => {
    const local = props.pathMatches
      .map((position) => position - offset)
      .filter((position) => position >= 0 && position < chunk.length);
    if (index > 0) out.push({ text: "/", hit: false, sep: true });
    for (const segment of toSegments(chunk, local)) {
      out.push({ ...segment, sep: false });
    }
    offset += chunk.length + 3;
  });
  return out;
});

const host = computed(() => {
  try {
    return new URL(props.bookmark.url).hostname.replace(/^www\./, "");
  } catch {
    return props.bookmark.url;
  }
});

const badgeLetter = computed(() => (props.bookmark.title.trim()[0] || "?").toUpperCase());

const badgeHue = computed(() => {
  const seed = host.value || props.bookmark.title;
  let hash = 0;
  for (const char of seed) hash = (hash * 31 + char.charCodeAt(0)) % 360;
  return hash;
});
</script>

<template>
  <div
    class="row"
    :class="{ 'is-selected': selected }"
    :style="{ '--depth': depth }"
    @click="emit('open')"
  >
    <span class="row__badge" :style="{ '--badge-hue': badgeHue }">{{ badgeLetter }}</span>

    <div class="row__main">
      <div class="row__title">
        <template v-for="(segment, index) in titleSegments" :key="index">
          <mark v-if="segment.hit">{{ segment.text }}</mark>
          <span v-else>{{ segment.text }}</span>
        </template>
      </div>
      <div class="row__path">
        <template v-for="(segment, index) in pathSegments" :key="index">
          <span v-if="segment.sep" class="row__path-sep">{{ segment.text }}</span>
          <mark v-else-if="segment.hit">{{ segment.text }}</mark>
          <span v-else>{{ segment.text }}</span>
        </template>
      </div>
    </div>

    <div class="row__side">
      <span class="row__url" :title="bookmark.url">{{ host }}</span>
      <span v-if="bookmark.duplicates > 0" class="pill" title="同一链接出现在多个位置">×{{ bookmark.duplicates + 1 }}</span>
      <span v-if="showProfile" class="pill">{{ bookmark.profileLabel }}</span>
      <button class="iconbtn" title="移动到文件夹" @click.stop="emit('move')">
        <FolderInput :size="13" />
      </button>
      <button class="iconbtn" title="编辑标题或网址" @click.stop="emit('edit')">
        <Pencil :size="13" />
      </button>
      <button class="iconbtn" title="删除书签" @click.stop="emit('delete')">
        <Trash2 :size="13" />
      </button>
      <button
        class="iconbtn"
        :class="{ 'is-starred': starred }"
        :title="starred ? '取消收藏 (Ctrl+D)' : '收藏 (Ctrl+D)'"
        @click.stop="emit('star')"
      >
        <svg width="14" height="14" viewBox="0 0 16 16" :fill="starred ? 'currentColor' : 'none'">
          <path d="M8 2.2l1.75 3.6 3.95.56-2.86 2.8.68 3.94L8 11.24l-3.52 1.86.68-3.94-2.86-2.8 3.95-.56L8 2.2z" stroke="currentColor" stroke-width="1.1" stroke-linejoin="round" />
        </svg>
      </button>
      <span class="open-hint">打开 ↵</span>
    </div>
  </div>
</template>
