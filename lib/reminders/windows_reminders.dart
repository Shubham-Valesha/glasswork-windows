import 'package:flutter_local_notifications/flutter_local_notifications.dart';
import 'package:timezone/timezone.dart' as tz;

import 'reminder_plan.dart';
import 'reminders.dart';

/// Reminders on Windows: toasts the system raises at the minute they are due, whether or not
/// Glasswork is running, and puts back after a restart.
///
/// The toasts are drawn by the Windows Shell from the app's own identity, so one raised while
/// the window is closed still arrives, and clicking it brings Glasswork forward.
class WindowsReminders implements ReminderGateway {
  WindowsReminders([FlutterLocalNotificationsPlugin? plugin])
    : _plugin = plugin ?? FlutterLocalNotificationsPlugin();

  final FlutterLocalNotificationsPlugin _plugin;

  /// What the Start menu and the notification settings list this app as.
  static const appUserModelId = 'dev.mrhyperion.glasswork';

  /// The identity Windows keeps for this app's toasts. Fixed, so every version of Glasswork
  /// is the same app to the Shell rather than a new one beside the old.
  static const guid = '7f0f3a52-9d0b-4c39-8f5a-2b6b0f1c4a7e';

  /// How a reminder shows: a title, a line under it, and buttons for its task. Windows hands
  /// back only the button's own argument, so the task's id travels in it, before a `|`.
  static NotificationDetails _details({Duration? snooze, String? taskId}) =>
      NotificationDetails(
        windows: WindowsNotificationDetails(
          scenario: WindowsNotificationScenario.reminder,
          duration: WindowsNotificationDuration.long,
          actions: [
            if (snooze != null && taskId != null) ...[
              // Both open the app, which does the work, rather than writing to the database
              // from a second engine beside the app's own.
              WindowsAction(
                content: 'Mark done',
                arguments: '$taskId|done',
              ),
              WindowsAction(
                content: snoozeLabel(snooze),
                arguments: '$taskId|snooze',
              ),
            ],
          ],
        ),
      );

  /// The task and button a toast hands back: the task's id, then the action's name, if it was
  /// a button rather than the toast itself.
  static ReminderResponse? _read(NotificationResponse response) {
    final raw = response.payload;
    if (raw == null || raw.isEmpty) return null;
    final parts = raw.split('|');
    final taskId = parts.first;
    if (taskId.isEmpty) return null;
    ReminderAction? action;
    for (final candidate in ReminderAction.values) {
      if (parts.length > 1 && candidate.name == parts[1]) action = candidate;
    }
    return ReminderResponse(taskId: taskId, action: action);
  }

  @override
  Future<ReminderResponse?> start(
    void Function(ReminderResponse response) onResponse,
  ) async {
    await _plugin.initialize(
      settings: const InitializationSettings(
        windows: WindowsInitializationSettings(
          appName: 'Glasswork',
          appUserModelId: appUserModelId,
          guid: guid,
        ),
      ),
      onDidReceiveNotificationResponse: (response) {
        final read = _read(response);
        if (read != null) onResponse(read);
      },
    );
    // A toast that starts the app is a launch argument on Windows, not a callback: nothing to
    // hand back here, and the reminder it names is already due on Today.
    return null;
  }

  @override
  Future<bool> permitted() async {
    // Windows leaves this to the person's notification settings, which an app without a
    // package identity cannot read; a toast that cannot show simply does not.
    return true;
  }

  @override
  Future<bool> requestPermission() async => true;

  @override
  Future<bool> showSample() async {
    await _plugin.show(
      id: ReminderPlan.sampleId,
      title: SampleReminder.title,
      body: SampleReminder.body,
      notificationDetails: _details(),
    );
    return true;
  }

  @override
  Future<bool> announce(String title, String body) async {
    await _plugin.show(
      id: ReminderPlan.announceId,
      title: title,
      body: body,
      notificationDetails: _details(),
    );
    return true;
  }

  @override
  Future<void> schedule(List<PlannedReminder> reminders, {required Duration snooze}) async {
    // A reminder moved to a new time should not also arrive at the old one. Windows can only
    // do this for an app with a package identity; without one the calls do nothing, which is
    // why they are allowed to fail quietly here.
    final wanted = {for (final reminder in reminders) reminder.id};
    try {
      for (final pending in await _plugin.pendingNotificationRequests()) {
        if (!wanted.contains(pending.id)) await _plugin.cancel(id: pending.id);
      }
    } on Object {
      // Nothing to tidy, or nothing that can be.
    }

    for (final reminder in reminders) {
      try {
        await _plugin.zonedSchedule(
          id: reminder.id,
          title: reminder.title,
          body: reminder.body.isEmpty ? null : reminder.body,
          scheduledDate: tz.TZDateTime.from(reminder.at, tz.UTC),
          notificationDetails: _details(snooze: snooze, taskId: reminder.taskId),
          // Windows has no notion of exact or inexact: every toast is exact.
          androidScheduleMode: AndroidScheduleMode.inexactAllowWhileIdle,
          payload: reminder.taskId,
        );
      } on ArgumentError {
        // Came due while the plan was being applied. The next plan leaves it out.
      }
    }
  }
}
