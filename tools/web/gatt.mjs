export async function waitForGatt(promise, signal, timeoutMs = 45000) {
  let timer;
  let abort;
  const limit = new Promise((_, reject) => {
    abort = () => reject(signal.reason);
    if (signal.aborted) abort();
    else signal.addEventListener("abort", abort, { once: true });
    timer = setTimeout(() => reject(new DOMException(`GATT操作が${timeoutMs / 1000}秒でタイムアウトしました`, "TimeoutError")), timeoutMs);
  });
  try {
    return await Promise.race([promise, limit]);
  } finally {
    clearTimeout(timer);
    signal.removeEventListener("abort", abort);
  }
}
