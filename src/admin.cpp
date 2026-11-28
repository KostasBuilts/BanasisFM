#include "admin.h"

#include <Preferences.h>
#include <string.h>

namespace {
char pass[64] = "";
}

void adminBegin() {
  Preferences prefs;
  prefs.begin("admin", false);  // read-write so the namespace exists on first boot
  if (prefs.isKey("pass")) prefs.getString("pass", pass, sizeof(pass));
  prefs.end();
}

const char *adminPassword() { return pass; }

bool adminValid(const char *p, size_t len) { return len >= 8 && len <= 63 && strlen(p) == len; }

bool adminSave(const char *p) {
  size_t len = strlen(p);
  if (!adminValid(p, len)) return false;
  Preferences prefs;
  prefs.begin("admin", false);
  bool ok = prefs.putString("pass", p) == len;
  prefs.end();
  return ok;
}
