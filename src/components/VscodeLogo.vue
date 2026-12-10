<script setup lang="ts">
/**
 * Official Visual Studio Code mark (the blue "flap"), used instead of a generic
 * code glyph so the VS Code section is recognisable at a glance.
 */
withDefaults(defineProps<{ size?: number }>(), { size: 18 });
</script>

<template>
  <svg
    :width="size"
    :height="size"
    viewBox="0 0 24 24"
    fill="none"
    xmlns="http://www.w3.org/2000/svg"
    aria-hidden="true"
  >
    <path
      d="M23.15 2.587 18.21.21a1.494 1.494 0 0 0-1.705.29l-9.46 8.63-4.12-3.128a.999.999 0 0 0-1.276.057L.327 7.261a1 1 0 0 0 .007 1.474L3.86 12 .334 15.26a1 1 0 0 0-.007 1.475l1.323 1.204a.999.999 0 0 0 1.277.056l4.12-3.13 9.46 8.63c.4.365 1.004.457 1.5.297l5.037-2.407A1.5 1.5 0 0 0 23.5 20.168V3.83a1.5 1.5 0 0 0-.35-.945zM18 17.972 11.32 12 18 6.028v11.944z"
      fill="#007ACC"
    />
  </svg>
</template>
