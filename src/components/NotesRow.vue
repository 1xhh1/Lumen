<script setup lang="ts">
import { computed, nextTick, ref, watch } from "vue";
import { Check, Copy, Pencil, Pin, PinOff, Trash2, X } from "@lucide/vue";
import type { Note } from "../lib/api";
import { relativeTime } from "../lib/time";

const props = defineProps<{
  note: Note;
  selected: boolean;
  /** When true the row turns into an inline editor for this note. */
  editing: boolean;
}>();

const emit = defineEmits<{
  copy: [];
  pin: [];
  edit: [];
  remove: [];
  commit: [text: string];
  cancel: [];
}>();

const draft = ref("");

watch(
  () => props.editing,
  (editing) => {
    if (editing) {
      draft.value = props.note.content;
      void nextTick(() => {
        document.querySelector<HTMLInputElement>(".nrow--editing input")?.focus();
        document.querySelector<HTMLInputElement>(".nrow--editing input")?.select();
      });
    }
  },
);

const when = computed(() => relativeTime(props.note.updatedMs || props.note.createdMs) || "刚刚");

function onKeydown(event: KeyboardEvent) {
  if (event.key === "Enter") {
    event.preventDefault();
    event.stopPropagation();
    emit("commit", draft.value);
  } else if (event.key === "Escape") {
    event.preventDefault();
    event.stopPropagation();
    emit("cancel");
  }
}
</script>

<template>
  <div
    v-if="editing"
    class="nrow nrow--editing"
    :class="{ 'is-selected': selected }"
    @keydown="onKeydown"
  >
    <input
      v-model="draft"
      class="nrow__editor"
      type="text"
      spellcheck="false"
      maxlength="500"
      @click.stop
    />
    <div class="nrow__side">
      <button class="nact" title="保存（Enter）" @click.stop="emit('commit', draft)">
        <Check :size="13" />
      </button>
      <button class="nact" title="取消（Esc）" @click.stop="emit('cancel')">
        <X :size="13" />
      </button>
    </div>
  </div>

  <div v-else class="nrow" :class="{ 'is-selected': selected, 'is-pinned': note.pinned }">
    <span class="nrow__pin" title="置顶便签">
      <Pin :size="11" :stroke-width="2.2" />
    </span>

    <div class="nrow__main">
      <div class="nrow__text" :title="note.content">{{ note.content }}</div>
    </div>

    <div class="nrow__side">
      <button class="nact" title="复制内容" @click.stop="emit('copy')">
        <Copy :size="13" />
      </button>
      <button
        class="nact"
        :title="note.pinned ? '取消置顶' : '置顶'"
        @click.stop="emit('pin')"
      >
        <PinOff v-if="note.pinned" :size="13" />
        <Pin v-else :size="13" />
      </button>
      <button class="nact" title="编辑" @click.stop="emit('edit')">
        <Pencil :size="13" />
      </button>
      <button class="nact nact--danger" title="删除" @click.stop="emit('remove')">
        <Trash2 :size="13" />
      </button>
      <span class="nrow__when">{{ when }}</span>
    </div>
  </div>
</template>
