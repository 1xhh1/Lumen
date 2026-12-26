<script setup lang="ts">
/**
 * Winc app mark: dark rounded tile with the ribbon "W" and its blue fold,
 * flattened from the official icon so it stays legible at 16-18 px.
 */
withDefaults(defineProps<{ size?: number }>(), { size: 18 });
</script>

<template>
  <svg
    :width="size"
    :height="size"
    viewBox="0 0 1024 1024"
    fill="none"
    xmlns="http://www.w3.org/2000/svg"
    aria-hidden="true"
  >
    <rect x="52" y="52" width="920" height="918" rx="222" fill="#1a1b20" />
    <g transform="translate(0, -28)">
      <path
        d="M 178 448 C 174 425, 193 405, 219 400 C 253 391, 288 402, 301 429 C 316 464, 339 533, 357 579 L 424 447 C 440 413, 468 398, 504 397 C 547 395, 579 412, 595 445 C 612 481, 636 541, 655 586 L 710 467 C 722 440, 739 430, 759 433 C 790 435, 817 450, 825 474 C 830 487, 823 503, 817 517 L 754 658 C 737 700, 706 729, 664 730 C 618 733, 584 711, 565 671 C 546 628, 529 567, 513 523 L 455 654 C 435 703, 405 729, 364 730 C 318 733, 286 714, 267 679 C 246 640, 209 536, 182 464 C 179 457, 178 452, 178 448 Z"
        fill="#f4f5f8"
      />
      <path
        d="M 357 579 L 424 447 C 429 437, 435 430, 442 427 C 461 423, 479 442, 491 467 C 500 486, 507 506, 513 523 L 450 663 C 437 669, 422 667, 409 662 C 386 653, 371 618, 357 579 Z"
        fill="#c6c9d2"
      />
      <path
        d="M 655 586 L 710 467 C 722 440, 739 430, 759 433 C 790 435, 817 450, 825 474 C 830 487, 823 503, 817 517 L 754 658 C 751 664, 744 667, 736 668 C 714 672, 696 661, 682 645 C 671 632, 662 608, 655 586 Z"
        fill="#3a66f5"
      />
    </g>
  </svg>
</template>
