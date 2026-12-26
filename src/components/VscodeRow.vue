<script setup lang="ts">
import { computed } from "vue";
import {
  Copy,
  FolderOpen,
  GitBranch,
  SquareTerminal,
  TriangleAlert,
} from "@lucide/vue";
import VscodeLogo from "./VscodeLogo.vue";
import WincLogo from "./WincLogo.vue";
import type { VscodeEntry } from "../lib/api";
import { relativeTime } from "../lib/time";

const props = withDefaults(
  defineProps<{
    entry: VscodeEntry;
    selected: boolean;
    /** Which editor the row belongs to; switches the tile mark. */
    variant?: "vscode" | "winc";
  }>(),
  { variant: "vscode" },
);

const emit = defineEmits<{ open: []; action: [kind: "terminal" | "explorer" | "copy"] }>();

const isRemote = computed(() => props.entry.kind.startsWith("remote"));

const shownPath = computed(() => {
  const path = props.entry.path;
  if (isRemote.value && path.includes(":")) return path.slice(path.indexOf(":") + 1);
  return path;
});

const when = computed(() => relativeTime(props.entry.lastUsedMs));
// Entries from older snapshots (or a missing git) may lack these fields.
const branch = computed(() => (props.entry.gitBranch ?? "").replace(/^refs\/heads\//, ""));
const dirty = computed(() => props.entry.gitDirty ?? 0);

const remoteLabel = computed(() => {
  const kind = props.entry.kind.split(":")[1] ?? "remote";
  return kind.replace("-remote", "");
});
</script>

<template>
  <div
    class="vrow"
    :class="{ 'is-selected': selected, 'is-missing': !entry.exists }"
    @click="emit('open')"
  >
    <span class="vrow__tile" :class="{ 'is-remote': isRemote, 'is-winc': variant === 'winc' }">
      <WincLogo v-if="variant === 'winc'" :size="17" />
      <VscodeLogo v-else :size="17" />
    </span>

    <div class="vrow__main">
      <div class="vrow__title">
        <span class="vrow__name">{{ entry.name }}</span>

        <span v-if="isRemote" class="vtag vtag--remote" :title="`${remoteLabel} 远程会话`">
          {{ entry.remoteHost || remoteLabel }}
        </span>
        <span v-else-if="entry.kind === 'workspace'" class="vtag">工作区</span>

        <span v-if="branch" class="vtag vtag--branch" :title="dirty ? `${dirty} 个文件未提交` : '工作区干净'">
          <GitBranch :size="9" :stroke-width="2.2" />
          {{ branch }}
          <b v-if="dirty" class="vtag__dirty">●{{ dirty }}</b>
        </span>

        <span v-if="!entry.exists" class="vtag vtag--missing">
          <TriangleAlert :size="9" :stroke-width="2.2" />
          目录不存在
        </span>
      </div>
      <div class="vrow__path" :title="entry.path">{{ shownPath }}</div>
    </div>

    <div class="vrow__side">
      <button
        v-if="!isRemote && entry.exists"
        class="vact"
        title="在终端打开（已 cd 到项目目录）"
        @click.stop="emit('action', 'terminal')"
      >
        <SquareTerminal :size="13" />
      </button>
      <button
        v-if="!isRemote && entry.exists"
        class="vact"
        title="在资源管理器中打开"
        @click.stop="emit('action', 'explorer')"
      >
        <FolderOpen :size="13" />
      </button>
      <button
        v-if="!isRemote && entry.exists"
        class="vact"
        title="复制路径"
        @click.stop="emit('action', 'copy')"
      >
        <Copy :size="13" />
      </button>
      <span class="vrow__when">{{ when }}</span>
    </div>
  </div>
</template>
