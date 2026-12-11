<script setup lang="ts">
import {
  ChevronRight,
  Folder,
  FolderOpen,
  FolderPen,
  FolderPlus,
  Star,
  Trash2,
} from "@lucide/vue";

defineProps<{
  name: string;
  total: number;
  depth: number;
  expanded: boolean;
  selected: boolean;
  /** Root-level synthetic folders cannot be renamed or deleted. */
  manageable: boolean;
}>();

const emit = defineEmits<{
  toggle: [];
  open: [];
  addBookmark: [];
  newFolder: [];
  rename: [];
  delete: [];
}>();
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
    <span class="frow__actions">
      <button class="iconbtn" title="收藏一个书签到此处" @click.stop="emit('addBookmark')">
        <Star :size="13" />
      </button>
      <button v-if="manageable" class="iconbtn" title="在此新建子文件夹" @click.stop="emit('newFolder')">
        <FolderPlus :size="13" />
      </button>
      <button v-if="manageable" class="iconbtn" title="重命名文件夹" @click.stop="emit('rename')">
        <FolderPen :size="13" />
      </button>
      <button v-if="manageable" class="iconbtn" title="删除文件夹" @click.stop="emit('delete')">
        <Trash2 :size="13" />
      </button>
    </span>
  </div>
</template>
