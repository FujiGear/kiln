// The map dialog behind "Pick on the map" (./spot.ts): the admin map in a dialog, every menu of it starting with "Use
// this spot". Mounted once by the admin routes (../index.tsx AdminLayout); a host that mounts pages on its own mounts
// <MapPickHost/> beside them to offer it. The map here is the Map page's own (the same view, markers and live
// overlays), so a spot can be a place on the relief, a marker, a player, a waypoint, a grave, an altar or a zone.
import { useEffect, useState } from "react";
import { useT } from "../../i18n";
import { MapView } from "../map/MapView";
import { Button, Modal } from "../ui";
import { answerSpot, spotHost, useSpotPick } from "./spot";

export function MapPickHost() {
  const t = useT();
  const req = useSpotPick((s) => s.req);
  useEffect(() => spotHost(), []);
  const [h, setH] = useState(520);
  useEffect(() => {
    if (!req) return;
    // a phone: the title and the hint wrap, so they take more of the window's height
    const fit = () => setH(Math.max(320, Math.min(680, window.innerHeight - (window.innerWidth <= 760 ? 330 : 260))));
    fit();
    window.addEventListener("resize", fit);
    return () => window.removeEventListener("resize", fit);
  }, [req]);
  return (
    <Modal open={!!req} title={req?.title ?? t("admin.pick.spot.title")} width={1120} onClose={() => answerSpot(req, null)}
      footer={<Button variant="ghost" onClick={() => answerSpot(req, null)}>{t("common.cancel")}</Button>}>
      {req ? (
        <div className="ka-mappick">
          <p className="k-hint ka-mappick-hint">{t("admin.pick.spot.hint")}</p>
          <MapView height={h} pick={(pos) => answerSpot(req, pos)} />
        </div>
      ) : null}
    </Modal>
  );
}
