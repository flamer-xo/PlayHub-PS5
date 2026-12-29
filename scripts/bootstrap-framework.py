"""Fetch pinned public sources on the PC/CI; never contact a console."""
from pathlib import Path
import hashlib,json,sys,time,urllib.error,urllib.request
from framework_source import prepare_framework
from build_inputs import prepare_build_inputs


def fetch_with_retry(url, timeout=30, attempts=5, base_delay=1.0):
    """Download URL with exponential backoff on HTTP 5xx/429 and transient errors."""
    last_error = None
    for attempt in range(1, attempts + 1):
        try:
            with urllib.request.urlopen(url, timeout=timeout) as response:
                return response.read()
        except urllib.error.HTTPError as err:
            last_error = err
            if err.code not in (429, 500, 502, 503, 504) or attempt == attempts:
                raise
        except (urllib.error.URLError, TimeoutError, OSError) as err:
            last_error = err
            if attempt == attempts:
                raise
        delay = base_delay * (2 ** (attempt - 1))
        print(f"Transient download error for {url} (attempt {attempt}/{attempts}): {last_error}; retrying in {delay:.1f}s", flush=True)
        time.sleep(delay)
    raise RuntimeError(f"Failed to download {url}: {last_error}")


def main():
    root=Path(__file__).resolve().parents[1]
    framework=root/'vendor/ps5-react'
    prepare_framework(root,framework)
    prepare_build_inputs(root,framework)
    sys.path.insert(0,str(framework/'tools'))
    import common
    for name in ('embeddedReact','platform','quickjsSource'):common.dependency(name,framework/'.deps'/name)
    review_lock=json.loads((root/'scripts/sdk-review-lock.json').read_text())
    target=root/'vendor/trofy-sdk-review';target.mkdir(parents=True,exist_ok=True)
    for name,sha in review_lock['files'].items():
        path=target/name
        if not path.exists():
            raw=fetch_with_retry('https://raw.githubusercontent.com/ps5-payload-dev/sdk/v0.42/crt/'+name,timeout=30,attempts=5)
            if hashlib.sha256(raw).hexdigest()!=sha:raise RuntimeError('SDK review hash mismatch: '+name)
            path.write_bytes(raw)
        if hashlib.sha256(path.read_bytes()).hexdigest()!=sha:raise RuntimeError('SDK review changed: '+name)
    print('Pinned framework and SDK review sources verified')


if __name__ == '__main__':
    main()
