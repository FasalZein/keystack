# Which files of the repository the tests can see. Sourced by test-proof.sh and test-changed.sh; the caller stands in the root.

# The pages a test reads, one path per line. Every other page is free: no test can see it.
test_pages() {
  {
    grep -rhoE '(docs|changelog)/[A-Za-z0-9_./-]+\.md' src libs tests --include='*_tests.blood' --include='*.c' --include='*.m' --include='*.h'
    grep -rhoE 'Fs\.[a-z_]+\("[^"]+\.md"' src libs --include='*.blood' | sed 's/^[^"]*"//; s/"$//'
  } | sort -u
}

# A test that lists the folder of the pages, or makes their names, sees them all.
test_pages_all() {
  grep -rqE 'Fs\.(list|walk|read[a-z_]*)\("(\.|docs|changelog)(/?"|/[^"]*\$)' src libs --include='*.blood'
}

# page_is_free PATH: a page no test reads. Set TEST_PAGES and TEST_PAGES_ALL first (test_pages_load).
test_pages_load() {
  TEST_PAGES="$(test_pages)"
  TEST_PAGES_ALL=0
  if test_pages_all; then TEST_PAGES_ALL=1; fi
}
page_is_free() {
  case "$1" in docs/*|changelog/*|.agents/*|*.md) ;; *) return 1 ;; esac
  [ "$TEST_PAGES_ALL" = 0 ] || return 1
  case $'\n'"$TEST_PAGES"$'\n' in *$'\n'"$1"$'\n'*) return 1 ;; esac
}

# Is this folder the top of a Git checkout? (Not by its path: /tmp has two names on a Mac.)
at_git_top() { [ -z "$(git rev-parse --show-cdup 2>/dev/null || echo no)" ]; }

# Every file that is part of this tree, separated by NUL: known to Git or new, without what .gitignore leaves out.
# A copy without Git (the second Mac) has the same files, so it gets the same list.
tree_files() {
  if at_git_top; then
    git ls-files -z --cached --others --exclude-standard
  else
    find . \( -name .git -o -name .blood -o -name .build -o -name .gridlines -o -name .toolchain -o -path ./node_modules \
      -o -path ./std -o -path ./libs/switchblade_host/linux \) -prune -o \( -type f -o -type l \) ! -name .DS_Store -print0 |
      tr '\0' '\n' | sed 's|^\./||' | tr '\n' '\0'
  fi
}
