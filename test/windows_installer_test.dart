@TestOn('windows')
library;

import 'dart:io';

import 'package:flutter_test/flutter_test.dart';

/// The Windows installer, compiled for real and installed into a folder of its own.
///
/// It installs, updates in place and uninstalls a stand-in for the app the way it does the
/// real one, and these check what lands where and what is left behind. Compiling it is Inno
/// Setup's work, so the tests are skipped where Inno Setup is not installed: set
/// INNO_SETUP to its folder, or install it where it puts itself.
void main() {
  const appName = 'Glasswork';
  const key = r'HKCU\Software\Classes\AppUserModelId\dev.mrhyperion.glasswork';
  const timeout = Timeout(Duration(minutes: 5));

  final iscc = _findIscc();
  final skip = iscc == null ? 'Compiling the installer needs Inno Setup 6' : false;

  late Directory root;

  setUp(() {
    root = Directory.systemTemp.createTempSync('glasswork-installer');
  });
  tearDown(() {
    // Installed and uninstalled by each test; this is for the run that stopped halfway.
    if (_shortcut.existsSync()) _shortcut.deleteSync();
    try {
      root.deleteSync(recursive: true);
    } on FileSystemException {
      // The uninstaller is still carrying on in a copy of itself; it has its own folder.
    }
  });

  /// A stand-in for the release build: a program, and a file saying which version it is.
  String bundle(String version) {
    final dir = Directory('${root.path}/bundle-$version')..createSync();
    File('${dir.path}/glasswork.exe').writeAsStringSync('built $version\n');
    File('${dir.path}/data/which')
      ..createSync(recursive: true)
      ..writeAsStringSync(version);
    return dir.path;
  }

  Future<String> build(String version) async {
    final output = '${root.path}/setup-$version.exe';
    final result = await Process.run('powershell', [
      '-NoProfile',
      '-NonInteractive',
      '-ExecutionPolicy',
      'Bypass',
      '-File',
      'windows/packaging/build_installer.ps1',
      '-Source',
      bundle(version),
      '-Version',
      version,
      '-Output',
      output,
      if (iscc != null) ...['-Iscc', iscc],
    ]);
    expect(result.exitCode, 0, reason: '${result.stdout}${result.stderr}');
    expect(File(output).existsSync(), isTrue, reason: 'the installer was written');
    return output;
  }

  /// Runs the installer, or the uninstaller it leaves behind, the way it runs unattended.
  Future<void> silently(String program, List<String> arguments) async {
    final result = await Process.run(program, [
      '/VERYSILENT',
      '/SUPPRESSMSGBOXES',
      '/NORESTART',
      ...arguments,
    ]);
    expect(result.exitCode, 0, reason: '${result.stdout}${result.stderr}');
  }

  /// Whether [path] has gone, waiting for it: the uninstaller carries on in a copy of
  /// itself, so it is not necessarily done when running it returns.
  Future<bool> until(Future<bool> Function() gone) async {
    final deadline = DateTime.now().add(const Duration(seconds: 60));
    while (DateTime.now().isBefore(deadline)) {
      if (await gone()) return true;
      await Future<void>.delayed(const Duration(milliseconds: 250));
    }
    return gone();
  }

  test(
    'installs for the person who ran it, then updates in place',
    () async {
      final app = '${root.path}/installed/$appName';
      final setup = await build('0.1.0+1');
      await silently(setup, ['/DIR=$app']);

      // The app, what it needs beside it, and the way back out.
      expect(File('$app/glasswork.exe').readAsStringSync(), 'built 0.1.0+1\n');
      expect(File('$app/data/which').readAsStringSync(), '0.1.0+1');
      expect(File('$app/unins000.exe').existsSync(), isTrue);
      expect(
        _shortcut.existsSync(),
        isTrue,
        reason: 'a shortcut in the Start menu, unless that was turned off',
      );

      // Where it is reachable from, so its reminders can be toasts.
      expect(
        Process.runSync('reg', ['query', key]).exitCode,
        0,
        reason: 'the app is registered with the Shell',
      );

      // Installing a second build over the first replaces it rather than sitting beside it.
      final second = await build('0.2.0+2');
      await silently(second, ['/DIR=$app']);
      expect(File('$app/glasswork.exe').readAsStringSync(), 'built 0.2.0+2\n');
      expect(File('$app/data/which').readAsStringSync(), '0.2.0+2');
      expect(
        Directory('${root.path}/installed').listSync().length,
        1,
        reason: 'one installation, not two',
      );

      await silently('$app/unins000.exe', []);
    },
    skip: skip,
    timeout: timeout,
  );

  test(
    'uninstalls, leaving nothing behind',
    () async {
      final app = '${root.path}/installed/$appName';
      final setup = await build('0.2.0+2');
      await silently(setup, ['/DIR=$app']);
      expect(Directory(app).existsSync(), isTrue);

      await silently('$app/unins000.exe', []);

      expect(
        await until(() async => !Directory(app).existsSync()),
        isTrue,
        reason: 'the folder it made is taken away',
      );
      expect(
        await until(() async => !_shortcut.existsSync()),
        isTrue,
        reason: 'and the shortcut with it',
      );
      expect(
        Process.runSync('reg', ['query', key]).exitCode,
        isNot(0),
        reason: 'nothing is left that could wake an app that is not there',
      );
    },
    skip: skip,
    timeout: timeout,
  );

  test('a folder that is not a build of the app is refused', () async {
    final result = await Process.run('powershell', [
      '-NoProfile',
      '-NonInteractive',
      '-ExecutionPolicy',
      'Bypass',
      '-File',
      'windows/packaging/build_installer.ps1',
      '-Source',
      root.path,
      '-Version',
      '0.0.0',
      '-Output',
      '${root.path}/setup.exe',
    ]);
    expect(result.exitCode, isNot(0));
    expect('${result.stdout}${result.stderr}', contains('does not hold a Glasswork build'));
    expect(File('${root.path}/setup.exe').existsSync(), isFalse);
  });
}

/// Where Inno Setup 6 has put its compiler.
String? _findIscc() {
  final named = Platform.environment['INNO_SETUP'];
  final local = Platform.environment['LOCALAPPDATA'];
  for (final path in [
    if (named != null && named.isNotEmpty) named,
    if (local != null) '$local\\Programs\\Inno Setup 6\\ISCC.exe',
    r'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
    r'C:\Program Files\Inno Setup 6\ISCC.exe',
  ]) {
    final exe = path.toLowerCase().endsWith('.exe') ? path : '$path\\ISCC.exe';
    if (File(exe).existsSync()) return exe;
  }
  return null;
}

/// The Start menu shortcut the installer makes, which is where Windows looks for one.
final File _shortcut = File(
  '${Platform.environment['APPDATA']}\\Microsoft\\Windows\\Start Menu\\Programs\\Glasswork.lnk',
);
