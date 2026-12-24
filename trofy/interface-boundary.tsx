import { Component } from "react";
import type { ReactNode } from "react";
import { View } from "@ps5-react/core";
import { Label } from "./ui";

// A render exception must not leave the last splash frame looking like an
// endless collection. This fallback does no reads, retries or writes.
export class InterfaceBoundary extends Component<{ children: ReactNode }, { failed: boolean }> {
  state = { failed: false };
  static getDerivedStateFromError() { return { failed: true }; }
  render() {
    if (!this.state.failed) return this.props.children;
    return <View style={{ width: 1600, height: 900, backgroundColor: "#112236", alignItems: "center", justifyContent: "center", gap: 22 }}>
      <Label size={44} color="#FFFFFF" bold>Play Hub</Label>
      <Label size={29} color="#FFFFFF">Não foi possível abrir a interface</Label>
      <Label size={20} color="#B7C9DD">Feche o aplicativo pelo botão OPTIONS.</Label>
      <Label size={17} color="#B7C9DD">Código: UI:RENDER</Label>
    </View>;
  }
}
