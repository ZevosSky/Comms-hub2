#!/usr/bin/env bash
# For .github/workflows/newer-engine.yml: one issue that holds what renew.py --check has printed, and none when that is empty.
#   engine-issue.sh <file>
# Needs gh with GH_TOKEN and GH_REPO.
set -euo pipefail
title="Newer engine: a new release is due"
# Only one that this workflow has opened: anybody can open an issue with the same title.
number=$(TITLE=$title gh issue list --state open --limit 500 --json number,title,author \
    --jq '[.[] | select(.title == env.TITLE and .author.login == "app/github-actions")][0].number // empty')

if [ ! -s "$1" ]; then
    echo "Nothing is behind."
    [ -z "$number" ] || gh issue close "$number" --comment "All is renewed. Users get it with the next release."
elif [ -z "$number" ]; then
    gh issue create --title "$title" --body-file "$1"
elif [ "$(gh issue view "$number" --json body --jq .body | tr -d '\r')" = "$(cat "$1")" ]; then
    echo "Issue $number says so already."
else
    gh issue edit "$number" --body-file "$1"
    gh issue comment "$number" --body "There is something new since last week. The text above is up to date." # An edit sends no mail.
fi
