import { render } from "solid-js/web";

import { App } from "./App";
import { accessToken, nowSeconds, refreshSession } from "./auth/session";
import { isExpired } from "./lib/jwt";
import "./styles/app.css";

const root = document.getElementById("root")!;

// A valid stored access token renders the app immediately. Otherwise try the
// session cookie once before the first render, so a returning user never sees
// the login screen flash.
async function boot() {
  if (isExpired(accessToken(), nowSeconds())) await refreshSession();
  render(() => <App />, root);
}

void boot();
