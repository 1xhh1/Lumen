<script setup lang="ts">
import { computed } from "vue";
import { CodeXml, Layers, MonitorSmartphone, TriangleAlert } from "@lucide/vue";
import type { VscodeEntry } from "../lib/api";
import { relativeTime } from "../lib/time";

const props = defineProps<{
  entry: VscodeEntry;
  selected: boolean;
}>();

const emit = defineEmits<{ open: [] }>();

const isRemote = computed(() => props.entry.kind.startsWith("remote"));
const isWorkspace = computed(() => props.entry.kind === "workspace");

const accentHue = computed(() => {
  const seed = props.entry.uri;
  let hash = 0;
  for (const char of seed) hash = (hash * 31 + char.charCodeAt(0)) % 360;
  return hash;
});

const when = computed(() => relativeTime(props.entry.lastUsedMs));

// Remote paths look like "host:/home/user/x"; show host separately.
const shownPath = computed(() => {
  const path = props.entry.path;
  if (isRemote.value && path.includes(":")) return path.slice(path.indexOf(":") + 1);
  return path;
});
</script>

<template>
  <div
    class="vrow"
    :class="{ 'is-selected': selected, 'is-missing': !entry.exists }"
    :style="{ '--accent-hue': accentHue }"
    @click="emit('open')"
  >
    <span class="vrow__tile" :class="{ 'is-remote': isRemote }">
      <MonitorSmartphone v-if="isRemote" :size="16" :stroke-width="1.9" />
      <Layers v-else-if="isWorkspace" :size="16" :stroke-width="1.9" />
      <CodeXml v-else :size="16" :stroke-width="1.9" />
    </span>

    <div class="vrow__main">
      <div class="vrow__title">
        <span class="vrow__name">{{ entry.name }}</span>
        <span v-if="isRemote" class="vtag vtag--remote">{{ entry.remoteHost || "远程" }}</span>
        <span v-else-if="isWorkspace" class="vtag">工作区</span>
        <span v-if="!entry.exists" class="vtag vtag--missing">
          <TriangleAlert :size="9" :stroke-width="2.2" />
          目录不存在
        </span>
      </div>
      <div class="vrow__path" :title="entry.path">{{ shownPath }}</div>
    </div>

    <div class="vrow__side">
      <span class="vrow__when">{{ when }}</span>
      <span v-if="selected" class="open-hint">打开 ↵</span>
    </div>
  </div>
</template>
