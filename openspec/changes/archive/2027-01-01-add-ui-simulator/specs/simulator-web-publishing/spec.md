# Simulator Web Publishing Specification

## Purpose
Continuous integration for the UI simulator: build and test it on every relevant push and pull request, and publish the WebAssembly build of the simulator as a public web page on GitHub Pages from the default branch.

## ADDED Requirements

### Requirement: Build and test in CI
The repository SHALL have a GitHub Actions workflow that, on pushes to `master` and on pull requests that change the simulator, the firmware UI sources or the workflow, builds the headless simulator, runs the simulator smoke test, and builds the web simulator with a pinned Emscripten version.

#### Scenario: Pull request check
- **WHEN** a pull request changes files under `simulator/`, `firmware/common/`, `firmware/860C_850C/src/` or the workflow file
- **THEN** the workflow runs `make -C simulator test` and `make -C simulator web` and fails if either fails
- **AND** it does not deploy

#### Scenario: Pinned toolchain
- **WHEN** the workflow installs Emscripten
- **THEN** it installs one fixed version from the official `emscripten-core/emsdk` repository, so the published build does not change with new Emscripten releases

### Requirement: Deploy to GitHub Pages
The workflow SHALL publish the contents of `simulator/build/web` as the GitHub Pages site only for pushes to `master` and manual runs on `master`, with the official Pages actions, the `github-pages` environment and only the `pages: write` and `id-token: write` permissions beyond read access.

#### Scenario: Push to master
- **WHEN** a change to the simulator or firmware UI sources is pushed to `master` and the build and test job passes
- **THEN** the deploy job publishes the web build, and the page URL is shown on the `github-pages` environment

#### Scenario: Manual run
- **WHEN** the workflow is started manually on `master`
- **THEN** it builds, tests and deploys as for a push

#### Scenario: One deployment at a time
- **WHEN** a second deployment starts while one is running
- **THEN** the second waits, because both use the same concurrency group without cancelling the running one

### Requirement: Repository settings are not changed by the workflow
The workflow SHALL NOT change repository settings. Publishing SHALL require that a repository administrator has set GitHub Pages "Build and deployment" source to "GitHub Actions"; without it the deploy job fails and the build and test results stay valid.

#### Scenario: Pages not enabled
- **WHEN** the workflow runs on `master` and GitHub Pages is not enabled with source "GitHub Actions"
- **THEN** the build and test job still passes and only the deploy job fails, with the error from the Pages deploy action
- **AND** the workflow does not try to enable Pages itself
