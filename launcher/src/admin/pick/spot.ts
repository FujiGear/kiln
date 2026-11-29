// "Pick on the map" for coordinates: a form asks for a spot (pickSpot), the map dialog (./MapPick.tsx MapPickHost,
// mounted once by the admin routes) shows the map and answers with the spot the admin chose there. A small store and
// nothing else, so the forms (../common.tsx CoordInputs) and the map (../map/MapView.tsx) both use it without
// importing each other. Where no map dialog is mounted (a page a host mounts on its own) nothing is offered.
import { create } from "zustand";

/** A spot picked on the map. `y` is null where the map knows no height there (a spot on a map without height data):
 *  the form then keeps its own y, or asks for one; never a made-up height. */
export interface PickedSpot {
  x: number;
  y: number | null;
  z: number;
}

export interface SpotRequest {
  /** what the spot is for (the dialog's title) */
  title: string;
  resolve: (pos: PickedSpot | null) => void;
}

export const useSpotPick = create<{ req: SpotRequest | null; hosted: number }>(() => ({ req: null, hosted: 0 }));

/** A map dialog is on the page; call the returned function when it leaves. */
export function spotHost(): () => void {
  useSpotPick.setState((s) => ({ hosted: s.hosted + 1 }));
  return () => {
    const left = Math.max(0, useSpotPick.getState().hosted - 1);
    // the last dialog leaves: an open question gets no answer
    if (left === 0) useSpotPick.getState().req?.resolve(null);
    useSpotPick.setState((s) => ({ hosted: left, req: left === 0 ? null : s.req }));
  };
}

/** Asks for a spot on the map; resolves to it, or null (closed, another question took its place, no map dialog). */
export function pickSpot(title: string): Promise<PickedSpot | null> {
  const s = useSpotPick.getState();
  if (s.hosted <= 0) return Promise.resolve(null);
  s.req?.resolve(null);
  return new Promise((resolve) => useSpotPick.setState({ req: { title, resolve } }));
}

/** The map dialog's answer to the open question (null: closed without a spot). */
export function answerSpot(req: SpotRequest | null, pos: PickedSpot | null): void {
  if (!req || useSpotPick.getState().req !== req) return;
  useSpotPick.setState({ req: null });
  req.resolve(pos);
}
