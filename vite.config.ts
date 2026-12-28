import { defineConfig } from "vite";
import { fileURLToPath } from "node:url";
export default defineConfig({
  resolve: {
    alias: {
      "@ps5-react/core": fileURLToPath(
        new URL("./web/native-adapter.tsx", import.meta.url),
      ),
    },
  },
  build: {
    outDir: "dist/web",
    rollupOptions: { output: { manualChunks: {
      react: ["react", "react-dom"],
      translations: ["./trofy/locales.ts", "./trofy/locales-cjk.ts"],
    } } },
  },
  server: { strictPort: true },
});
