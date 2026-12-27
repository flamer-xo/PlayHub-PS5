// Session-only LRU for small metadata pages. Pixels live in the native pool.
export class PageCache<T> {
  private values = new Map<string, { value: T; bytes: number }>();
  private pending = new Map<string, Promise<T>>();
  private used = 0;
  private budget: number;
  private entries: number;
  constructor(budget: number, entries = 48) { this.budget = budget; this.entries = entries; }
  get(key: string) {
    const item = this.values.get(key);
    if (item) { this.values.delete(key); this.values.set(key, item); }
    return item?.value;
  }
  async read(key: string, load: () => Promise<T>, size: (value: T) => number): Promise<T> {
    const cached = this.get(key);
    if (cached !== undefined) return cached;
    const active = this.pending.get(key);
    if (active) return active;
    const job = load().then((value) => {
      const bytes = size(value);
      if (Number.isSafeInteger(bytes) && bytes >= 0 && bytes <= this.budget) {
        while (this.used + bytes > this.budget || this.values.size >= this.entries) {
          const oldest = this.values.keys().next().value;
          if (oldest === undefined) break;
          this.used -= this.values.get(oldest)!.bytes; this.values.delete(oldest);
        }
        this.values.set(key, { value, bytes }); this.used += bytes;
      }
      return value;
    }).finally(() => this.pending.delete(key));
    this.pending.set(key, job);
    return job;
  }
  deletePrefix(prefix: string) {
    for (const key of [...this.values.keys()]) {
      if (key.startsWith(prefix)) {
        this.used -= this.values.get(key)!.bytes;
        this.values.delete(key);
      }
    }
  }
  clear() { this.values.clear(); this.used = 0; }
  get bytes() { return this.used; }
  get count() { return this.values.size; }
}
