<script setup lang="ts">
import { computed } from "vue";
import { ArrowRight, CornerDownLeft } from "@lucide/vue";
import type { Detected } from "../lib/detect";

const props = defineProps<{
  detected: Detected;
  selected: boolean;
  busy: boolean;
}>();

const emit = defineEmits<{ run: [index: number] }>();

const primary = computed(() => props.detected.actions[0]);
const others = computed(() => props.detected.actions.slice(1));
</script>

<template>
  <div class="act" :class="{ 'is-selected': selected, 'is-busy': busy }">
    <span class="act__badge">{{ detected.badge }}</span>

    <div class="act__main">
      <div class="act__title">{{ detected.title }}</div>
      <div class="act__sub" :title="detected.subtitle">{{ detected.subtitle }}</div>
    </div>

    <div class="act__actions">
      <button class="act__primary" :disabled="busy" title="回车直接执行" @click="emit('run', 0)">
        <span>{{ primary?.label }}</span>
        <CornerDownLeft :size="12" :stroke-width="2" />
      </button>
      <button
        v-for="(action, index) in others"
        :key="action.id"
        class="act__alt"
        :disabled="busy"
        :title="action.hint"
        @click="emit('run', index + 1)"
      >
        {{ action.label }}
        <ArrowRight :size="11" />
      </button>
    </div>
  </div>
</template>
