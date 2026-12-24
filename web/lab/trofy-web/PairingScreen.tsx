import type { FormEventHandler } from "react";
import { PlayHubMark } from "./PlayHubMark";
import { WebLanguageSelect, type useWebLanguage } from "./web-language";
import "./pairing.css";

interface Props {
  locale: ReturnType<typeof useWebLanguage>;
  error?: string;
  checking?: boolean;
  busy?: boolean;
  retry?: () => void;
  action?: string;
  onSubmit?: FormEventHandler<HTMLFormElement>;
}

export function PairingScreen({ locale, error, checking, busy, retry, action, onSubmit }: Props) {
  const { t } = locale;
  if(checking||retry)return <main className="pin-screen"><section className="pin-card session-check" aria-live="polite">
    <div className="pin-brand"><PlayHubMark size={38} /><span>Play Hub Web</span></div>
    <p role="status">{t(checking?"Verificando sessão…":"O Play Hub Web está indisponível no momento.")}</p>
    {!checking&&retry&&<button className="pin-submit" onClick={retry}>{t("Tentar novamente")}</button>}
  </section></main>;
  return <main className="pin-screen">
    <section className="pin-card" aria-labelledby="pin-title">
      <div className="pin-brand-row">
        <div className="pin-brand"><PlayHubMark size={38} /><span>Play Hub Web</span></div>
        <WebLanguageSelect {...locale} />
      </div>
      <div className="pin-intro">
        <h1 id="pin-title">{t("Acesso à coleção")}</h1>
        <p id="pin-hint">{t(action ? "Use o PIN de seis dígitos da prévia." : "Use o PIN de seis dígitos configurado no Play Hub no PS5.")}</p>
      </div>
      <form className="pin-form" method="post" action={action} onSubmit={onSubmit}>
          <label htmlFor="pin">{t(action ? "PIN da prévia" : "PIN de acesso")}</label>
          <input id="pin" name="pin" type="text" inputMode="numeric" pattern="[0-9]{6}" maxLength={6}
            placeholder="······" autoComplete="off" aria-describedby={error ? "pin-hint pin-error" : "pin-hint"}
            aria-invalid={error === "PIN incorreto." || undefined} required
            onChange={event => {
              const input = event.currentTarget;
              input.value = input.value.replace(/[^0-9]/g, "");
            }} />
          {error && <p className="pin-error" id="pin-error" role="alert">{t(error)}</p>}
          <button className="pin-submit" disabled={busy} type="submit">{t(busy ? "Conectando…" : action ? "Entrar" : "Conectar")}</button>
        </form>
    </section>
  </main>;
}
