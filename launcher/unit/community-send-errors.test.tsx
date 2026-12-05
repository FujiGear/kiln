import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { SendError } from "../src/community/SendDialog";
import { DeckSendError } from "../src/community/DeckSend";

const blocked = { kind: "blocked", detail: {} };
const noop = () => {};
const desktop = (canSignIn: boolean, anon: boolean) => renderToStaticMarkup(
  <SendError err={blocked} anon={anon} size={1} retry={noop} sendWithout={noop} sendAnon={noop} save={noop} recheck={noop} signIn={canSignIn ? noop : undefined} />);
const deck = (canSignIn: boolean, anon: boolean) => renderToStaticMarkup(
  <DeckSendError err={blocked} anon={anon} size={1} canSignIn={canSignIn} />);

for (const [name, render] of [["desktop", desktop], ["Deck", deck]] as const) {
  test(`${name}: signed-in players are not told to sign in after a blocked report`, () => {
    // Non-members already have a Discord sign-in too, even though their reports go anonymously.
    for (const anon of [false, true]) {
      const html = render(false, anon);
      expect(html).toContain("The request was blocked");
      expect(html).toContain("blocked before reaching Kiln support");
      expect(html).toContain("Your draft is kept. Try again later.");
      expect(html.toLowerCase()).not.toContain("sign in");
      expect(html).not.toContain("Kiln support can&#x27;t be reached");
    }
  });

  test(`${name}: signed-out players may still try Discord after a blocked report`, () => {
    const html = render(true, true);
    expect(html).toContain("blocked before reaching Kiln support");
    expect(html).toContain("Your draft is kept");
    expect(html).toContain("sign in with Discord and send the report that way");
  });
}
