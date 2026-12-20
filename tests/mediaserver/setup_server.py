#!/usr/bin/env python3
"""next cycle P8 (§16): prepares a fresh Jellyfin or Emby server in Docker for tests/mediaserver/real_it.cpp.
setup_server.py <base> <user> <password> <out.json>: the first-run wizard through its API (an administrator with a
password), one Movies library on /media/movies with every internet metadata and image fetcher turned off (nothing about
the test files leaves the machine), a scan, then waits until the film is listed. Writes the film's id and the server's
product / version to out.json. Standard library only."""
import json, sys, time, urllib.request, urllib.error

base, user, password, out = sys.argv[1:5]
AUTH = 'MediaBrowser Client="V7 setup", Device="test", DeviceId="v7-setup", Version="1"'


def call(method, path, body=None, token=None, ok=(200, 204)):
    # a server still starting answers 503 ("is loading"): wait for it
    for _ in range(300):
        s, r = call1(method, path, body, token)
        if s != 503:
            return s, r
        time.sleep(1)
    return s, r


def call1(method, path, body=None, token=None):
    h = {'Content-Type': 'application/json', 'Accept': 'application/json',
         'Authorization': AUTH + (', Token="%s"' % token if token else ''),
         'X-Emby-Authorization': AUTH + (', Token="%s"' % token if token else '')}
    if token:
        h['X-Emby-Token'] = token   # Emby reads this one; Jellyfin 12 ignores it (the Authorization header carries it)
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(base + path, data=data, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            text = r.read().decode('utf-8', 'replace')
            return r.status, (json.loads(text) if text.strip().startswith(('{', '[')) else text)
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode('utf-8', 'replace')


for _ in range(240):   # the server's first start takes a while
    try:
        s, info = call('GET', '/System/Info/Public')
        if s == 200 and isinstance(info, dict) and info.get('Version'):
            break
    except Exception:
        pass
    time.sleep(1)
else:
    sys.exit('server did not start')
print('server:', info.get('ProductName'), info.get('Version'), 'wizard done:', info.get('StartupWizardCompleted'))

if not info.get('StartupWizardCompleted'):
    print('configuration', call('POST', '/Startup/Configuration',
                                {'UICulture': 'en-US', 'MetadataCountryCode': 'US', 'PreferredMetadataLanguage': 'en'})[0])
    s, first = call('GET', '/Startup/User')
    print('first user', s)
    body = {'Name': user, 'Password': password}
    if isinstance(first, dict) and first.get('Name'):
        body['CurrentName'] = first['Name']   # Emby asks for the current name of the user it made
    print('user', call('POST', '/Startup/User', body)[0])
    print('remote access', call('POST', '/Startup/RemoteAccess', {'EnableRemoteAccess': True, 'EnableAutomaticPortMapping': False})[0])
    print('complete', call('POST', '/Startup/Complete')[0])
    time.sleep(2)

s, login = call('POST', '/Users/AuthenticateByName', {'Username': user, 'Pw': password})
if s != 200:
    sys.exit('setup sign-in failed: HTTP %s %s' % (s, str(login)[:300]))
token, uid = login['AccessToken'], login['User']['Id']

s, folders = call('GET', '/Library/VirtualFolders', token=token)
if not any(f.get('Name') == 'Movies' for f in (folders if isinstance(folders, list) else [])):
    none = {'Type': 'Movie', 'MetadataFetchers': [], 'MetadataFetcherOrder': [], 'ImageFetchers': [], 'ImageFetcherOrder': []}
    opts = {'LibraryOptions': {'EnableRealtimeMonitor': False, 'EnableInternetProviders': False, 'MetadataSavers': [],
                               'DownloadImagesInAdvance': False, 'TypeOptions': [none],
                               'PathInfos': [{'Path': '/media/movies'}]}}
    s, r = call('POST', '/Library/VirtualFolders?name=Movies&collectionType=movies&refreshLibrary=true&paths=%2Fmedia%2Fmovies',
                opts, token=token)
    print('library', s, str(r)[:200])
print('scan', call('POST', '/Library/Refresh', token=token)[0])

film = None
for _ in range(180):
    s, items = call('GET', '/Users/%s/Items?Recursive=true&IncludeItemTypes=Movie' % uid, token=token)
    if s == 200 and isinstance(items, dict) and items.get('Items'):
        film = items['Items'][0]
        break
    time.sleep(1)
if film is None:
    sys.exit('the film was never listed')
json.dump({'product': info.get('ProductName'), 'version': info.get('Version'), 'film': film['Id'],
           'name': film.get('Name')}, open(out, 'w'))
print('film:', film.get('Name'), film['Id'])
