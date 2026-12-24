"""Print 100,000 fake entries with common prefixes for local benchmarks."""
for i in range(100000):
    digits = ''.join('あいうえおかきくけこ'[int(c)] for c in f'{i:05}')
    print(f'てすとあ{digits}\t試験{i}\tsynthetic')
