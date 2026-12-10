import { createApp } from "vue";
import App from "./App.vue";
import { applyTheme, readTheme } from "./lib/theme";
import "./styles.css";

// Apply the saved theme before first paint so there is no flash of light UI.
applyTheme(readTheme());

createApp(App).mount("#app");
