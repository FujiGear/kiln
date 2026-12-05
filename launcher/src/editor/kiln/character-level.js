// The applied registry result includes data packs and mod edits. Missing reports (before the first Kiln start),
// unreadable reports and a balance with no level-cap edit keep the vanilla cap. The backend bounds the report read.
import { useQuery } from '@tanstack/react-query';
import { useGame, usePoll } from '../../api/hooks';
import { readRegistryReport } from '../../registry/api';

export function characterLevelCap(text) {
  try {
    const report = JSON.parse(text);
    if (report?.format === 1 && Array.isArray(report.fields)) {
      const field = report.fields.find((f) => f?.registry === 'balance' && f.id === 'game:balance' && f.field === 'levelCap' && f.raw !== true);
      if (Number.isSafeInteger(field?.result) && field.result >= 1) return field.result;
    }
  } catch { /* no usable cap */ }
  return 50;
}

/** Shared by both character views (Equipment also serves the Deck); keep each install's report separate. */
export function useCharacterLevelCap() {
  const { game } = useGame();
  const query = useQuery({
    queryKey: ['editor-level-cap', game?.id], enabled: !!game, retry: false,
    queryFn: () => readRegistryReport(game.id), select: characterLevelCap,
    refetchInterval: usePoll(10_000),
  });
  return query.data ?? 50;
}
