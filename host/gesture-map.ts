// Use only the on-screen choice order and exact Yes/No labels; never infer
// approval from a question's wording, machine value, or a position alone.
export function gestureChoices(options: readonly string[]) {
  const labels = options.map(x => x.replace(/ \(default\)$/, '').trim().toLowerCase());
  const yes = labels.findIndex(x => x === 'yes' || x === '是');
  const no = labels.findIndex(x => x === 'no' || x === '否');
  const binary = labels.length === 2 && yes >= 0 && no >= 0;
  return {
    mode: binary ? 'yesno' as const : 'choices' as const,
    index(gesture: string): number | undefined {
      if (binary) return gesture === 'yes' ? yes : gesture === 'no' ? no : undefined;
      const index = ['finger1', 'finger2', 'finger3'].indexOf(gesture);
      return index >= 0 && index < labels.length ? index : undefined;
    },
  };
}
