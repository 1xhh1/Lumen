<script setup lang="ts">
import { ChevronRight, Folder, FolderOpen } from "@lucide/vue";

defineProps<{
  name: string;
  total: number;
  depth: number;
  expanded: boolean;
  selected: boolean;
}>();

const emit = defineEmits<{ toggle: [] }>();
</script>

<template>
  <div
    class="frow"
    :class="{ 'is-open': expanded, 'is-selected': selected }"
    :style="{ '--depth': depth }"
    @click="emit('toggle')"
  >
    <span class="frow__chevron">
      <ChevronRight :size="13" :stroke-width="2" />
    </span>
    <span class="frow__icon">
      <FolderOpen v-if="expanded" :size="15" :stroke-width="1.8" />
      <Folder v-else :size="15" :stroke-width="1.8" />
    </span>
    <span class="frow__name">{{ name }}</span>
    <span class="frow__count">{{ total }}</span>
  </div>
</template>
